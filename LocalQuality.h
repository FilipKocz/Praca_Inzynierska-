#pragma once
#include "Discretizer.h"

// Lokalna jakość dyskretyzacji: stosunek d_min / d_max dla k najbliższych sąsiadów punktu
// (ta sama miara, którą panel miar pokazuje dla wskazanego punktu). 1 = wszyscy sąsiedzi
// w tej samej odległości, mała wartość = nierówne sąsiedztwo (punkty zbyt blisko / dziura).
// Bez Medusy - własna siatka kubełkowa, żeby nie dołączać Medusy do GUI.

struct WorstPoint {
    int index = -1;        // -1: brak punktów wnętrza
    double ratio = 1.0;    // d_min / d_max
    double dMin = 0.0;     // odległość do najbliższego sąsiada
    double dMax = 0.0;     // odległość do k-tego sąsiada
    double dMean = 0.0;    // średnia odległość do k sąsiadów
};

// Punkt wnętrza (typ > 0) z najmniejszym d_min / d_max. Punkty brzegowe są pomijane,
// bo ich sąsiedztwo jest z natury jednostronne. skip: indeksy do pominięcia (np. już
// poprawione miejsca), skipRadius: pomija też punkty w tej odległości od nich.
WorstPoint findWorstPoint(const PointCloud& pc, int k,
                          const std::vector<int>& skip = {}, double skipRadius = 0.0);
