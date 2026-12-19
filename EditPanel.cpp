#include "EditPanel.h"
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

QString describeEdit(const EditOp& op) {
    const QString sphere = QString("S=(%1, %2, %3)   r=%4")
                               .arg(op.cx, 0, 'g', 4).arg(op.cy, 0, 'g', 4)
                               .arg(op.cz, 0, 'g', 4).arg(op.r, 0, 'g', 4);
    return op.kind == EditKind::Remove ? "Usuń   " + sphere
                                       : "Wypełnij   " + sphere + QString("   h=%1").arg(op.h);
}

namespace {
QDoubleSpinBox* makeSpin(double min, double max, double value, double step) {
    auto* s = new QDoubleSpinBox;
    s->setRange(min, max);
    s->setDecimals(4);
    s->setSingleStep(step);
    s->setValue(value);
    s->setKeyboardTracking(false);   // zmiana dopiero po Enter / strzałkach
    return s;
}
}  // namespace

EditPanel::EditPanel(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);

    auto* help = new QLabel("Ctrl + klik na punkt w widoku ustawia środek kuli edycji.\n"
                            "Punkty w kuli są podświetlone na żółto.");
    help->setWordWrap(true);
    layout->addWidget(help);

    cx_ = makeSpin(-1e4, 1e4, 0.0, 0.05);
    cy_ = makeSpin(-1e4, 1e4, 0.0, 0.05);
    cz_ = makeSpin(-1e4, 1e4, 0.0, 0.05);
    r_ = makeSpin(1e-4, 1e4, 0.2, 0.02);
    h_ = makeSpin(1e-4, 1e3, 0.02, 0.005);
    auto* centerRow = new QHBoxLayout;
    centerRow->addWidget(cx_);
    centerRow->addWidget(cy_);
    centerRow->addWidget(cz_);
    auto* form = new QFormLayout;
    form->addRow("Środek (x, y, z)", centerRow);
    form->addRow("Promień r", r_);
    form->addRow("Nowe h", h_);
    layout->addLayout(form);

    // Część półautomatyczna: program sam wskazuje najgorsze sąsiedztwo.
    auto* worstBtn = new QPushButton("Znajdź najgorszy punkt");
    auto* nextBtn = new QPushButton("Następny");
    worstBtn->setToolTip("Punkt wnętrza z najmniejszym d_min / d_max dla k sąsiadów\n"
                         "(k jak w panelu miar). Ustawia kulę edycji wokół niego.");
    nextBtn->setToolTip("Kolejny najgorszy punkt, z pominięciem już znalezionych miejsc.");
    auto* worstRow = new QHBoxLayout;
    worstRow->addWidget(worstBtn);
    worstRow->addWidget(nextBtn);
    layout->addLayout(worstRow);

    info_ = new QLabel;
    info_->setWordWrap(true);
    layout->addWidget(info_);

    auto* removeBtn = new QPushButton("Usuń punkty w kuli");
    auto* refillBtn = new QPushButton("Wypełnij ponownie z h");
    removeBtn->setToolTip("Usuwa punkty wnętrza z kuli. Punkty brzegowe zostają.");
    refillBtn->setToolTip("Usuwa punkty wnętrza z kuli i wypełnia ją od nowa\n"
                          "ze stałym odstępem h (GeneralFill ograniczony do kuli).");
    auto* opRow = new QHBoxLayout;
    opRow->addWidget(removeBtn);
    opRow->addWidget(refillBtn);
    layout->addLayout(opRow);

    list_ = new QListWidget;
    layout->addWidget(list_);

    auto* deleteBtn = new QPushButton("Usuń edycję");
    auto* undoBtn = new QPushButton("Cofnij ostatnią (Ctrl+Z)");
    auto* listRow = new QHBoxLayout;
    listRow->addWidget(deleteBtn);
    listRow->addWidget(undoBtn);
    layout->addLayout(listRow);

    for (QDoubleSpinBox* s : {cx_, cy_, cz_, r_})
        connect(s, &QDoubleSpinBox::valueChanged, this, [this] { emitSelection(); });
    connect(worstBtn, &QPushButton::clicked, this, [this] { emit findWorstRequested(false); });
    connect(nextBtn, &QPushButton::clicked, this, [this] { emit findWorstRequested(true); });
    connect(removeBtn, &QPushButton::clicked, this,
            [this] { emit applyRequested(currentOp(EditKind::Remove)); });
    connect(refillBtn, &QPushButton::clicked, this,
            [this] { emit applyRequested(currentOp(EditKind::Refill)); });
    connect(deleteBtn, &QPushButton::clicked, this, [this] {
        if (list_->currentRow() >= 0) emit removeEditRequested(list_->currentRow());
    });
    connect(undoBtn, &QPushButton::clicked, this, [this] { emit undoRequested(); });
    // Kliknięcie edycji na liście pokazuje jej kulę (i pozwala ją powtórzyć z innym h).
    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0 || row >= int(edits_.size())) return;
        const EditOp& op = edits_[row];
        updating_ = true;
        cx_->setValue(op.cx);
        cy_->setValue(op.cy);
        cz_->setValue(op.cz);
        r_->setValue(op.r);
        if (op.kind == EditKind::Refill) h_->setValue(op.h);
        updating_ = false;
        emitSelection();
    });
}

EditOp EditPanel::currentOp(EditKind kind) const {
    EditOp op;
    op.kind = kind;
    op.cx = cx_->value();
    op.cy = cy_->value();
    op.cz = cz_->value();
    op.r = r_->value();
    op.h = h_->value();
    return op;
}

void EditPanel::emitSelection() {
    if (updating_) return;
    emit selectionChanged(cx_->value(), cy_->value(), cz_->value(), r_->value());
}

void EditPanel::setCenter(double x, double y, double z) {
    updating_ = true;
    cx_->setValue(x);
    cy_->setValue(y);
    cz_->setValue(z);
    updating_ = false;
    emitSelection();
}

void EditPanel::setRadius(double r) { r_->setValue(r); }
void EditPanel::setH(double h) { h_->setValue(h); }
double EditPanel::radius() const { return r_->value(); }
void EditPanel::setInfo(const QString& text) { info_->setText(text); }

void EditPanel::setEdits(const std::vector<EditOp>& edits) {
    edits_ = edits;
    const QSignalBlocker block(list_);   // bez nadpisywania pól przy odświeżeniu listy
    list_->clear();
    for (size_t i = 0; i < edits.size(); ++i)
        list_->addItem(QString("%1. %2").arg(i + 1).arg(describeEdit(edits[i])));
}
