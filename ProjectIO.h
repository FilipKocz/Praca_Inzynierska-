#pragma once
#include <QString>
#include <QStringList>
#include <vector>
#include "Discretizer.h"

// Wszystko, co trzeba, żeby odtworzyć scenę. Punktów nie zapisujemy -
// po wczytaniu generuje je ponownie Medusa (GeneralFill ma stałe ziarno).
struct ProjectState {
    Scene scene;
    DensitySpec density;
    int pointSize = 4;
};

bool saveProject(const QString& path, const ProjectState& state, QString& error);

// warnings: problemy, które nie blokują wczytania (np. brak pliku STL).
// Projekty w wersji 1 (jedna lista brył, globalny przełącznik hybrydy) są przenoszone
// na trzy listy figur - opis zmian trafia do warnings.
bool loadProject(const QString& path, ProjectState& state, QStringList& warnings,
                 QString& error);
