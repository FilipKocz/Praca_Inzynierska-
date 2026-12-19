#pragma once
#include <string>
#include <vector>

// GUI nie widzi nagłówków Medusy: ciężki kod (Eigen, szablony) jest tylko w Discretizer.cpp.

struct PointCloud {
    std::vector<double> xyz;      // double, bo idzie do eksportu (float: ~7 cyfr)
    std::vector<int>    type;     // <0 brzeg, 1 wnętrze nieregularne, 2 wnętrze w siatce (hybryda)
    std::vector<double> normals;  // nx,ny,nz; zewnętrzna normalna brzegu, 0 dla wnętrza
    std::vector<int>    overlap;  // w ilu bryłach leży punkt
    std::vector<double> nnDist;   // d_min: odległość do najbliższego sąsiada
    int size() const { return static_cast<int>(type.size()); }
};

enum class ShapeKind { Box, Ball, Mesh, Cylinder };

// Własne h wewnątrz bryły (kula, sześcian, walec). Poza bryłami działa DensitySpec.
//   Linear:  h = hCenter w środku, liniowo do hSurface na powierzchni.
//   Formula: dowolny wzór h(x, y, z, s), s = odległość od powierzchni tej bryły
//            (0 na powierzchni, rośnie w głąb) - nie od brzegu całego obszaru.
enum class ZoneMode { None, Constant, Linear, Formula };

struct ZoneDensity {
    ZoneMode mode = ZoneMode::None;
    double hCenter = 0.02;
    double hSurface = 0.05;
    std::string formula = "0.02 + 0.05*s";
};

// Geometria figury - wspólna dla wszystkich trzech rodzajów figur.
// Sześcian: r = połowa krawędzi. Siatka: (cx, cy, cz) = przesunięcie, r = skala.
// Walec: r = promień, height = wysokość, axis = oś walca (0 = x, 1 = y, 2 = z).
struct ShapeGeometry {
    ShapeKind kind = ShapeKind::Ball;
    double cx = 0.0, cy = 0.0, cz = 0.0;
    double r = 0.5;
    double height = 1.0;   // tylko walec
    int axis = 2;          // tylko walec
    std::string file;      // tylko siatka
    double meshVolume = 0.0;   // w skali 1
};

// 1. Zwykła figura: dodawana do obszaru albo z niego wycinana, h z panelu Zagęszczenie.
struct ShapeSpec : ShapeGeometry {
    bool subtract = false;
};

// 2. Figura z własnym h: normalna część obszaru (zawsze dodawana), ale wewnątrz niej
//    obowiązuje jej własna funkcja h zamiast h całego projektu. Kula, sześcian, walec.
struct ZoneShapeSpec : ShapeGeometry {
    ZoneDensity zone{ZoneMode::Constant};
};

// 3. Obszar dyskretyzacji hybrydowej: figura pomocnicza, która nie należy do obszaru
//    (nie ma brzegu ani punktów). Wewnątrz niej - i dalej od brzegu obszaru niż layer -
//    regularna siatka sześcienna o kroku gridStep (HybridFill). Kula, sześcian, walec.
struct HybridShapeSpec : ShapeGeometry {
    double gridStep = 0.05;
    double layer = 0.1;
};


// Lokalna edycja gotowej dyskretyzacji w kuli (cx, cy, cz, r).
//   Remove: usuwa punkty wnętrza z kuli (punkty brzegowe zostają),
//   Refill: usuwa punkty wnętrza z kuli i wypełnia ją ponownie ze stałym odstępem h.
// Edycje są zapisywane jako lista operacji i wykonywane po kolei po każdym
// wygenerowaniu punktów, więc przetrwają zmianę parametrów i zapis projektu.
enum class EditKind { Remove, Refill };

struct EditOp {
    EditKind kind = EditKind::Refill;
    double cx = 0.0, cy = 0.0, cz = 0.0;
    double r = 0.2;
    double h = 0.02;   // tylko dla Refill
};


// Cała scena: trzy osobne listy figur i lista edycji lokalnych.
struct Scene {
    std::vector<ShapeSpec> shapes;
    std::vector<ZoneShapeSpec> zones;
    std::vector<HybridShapeSpec> hybrids;
    std::vector<EditOp> edits;
    bool empty() const { return shapes.empty() && zones.empty() && hybrids.empty(); }
};

struct MeshInfo {
    int vertices = 0, faces = 0;
    double volume = 0.0;
    double min[3] = {0, 0, 0}, max[3] = {0, 0, 0};
};

bool inspectMeshFile(const std::string& path, MeshInfo& info, std::string& error);

enum class DensityMode { Constant, Profile, Formula };

// Funkcja zagęszczenia h = odległość między sąsiednimi punktami.
// s = odległość punktu od brzegu obszaru.
//   Constant: h
//   Profile:  hMin dla s <= s1, liniowo do hMax przy s2, hMax dla s >= s2
//   Formula:  dowolny wzór h(x, y, z, s)
struct DensitySpec {
    DensityMode mode = DensityMode::Constant;
    double h = 0.05;
    double hMin = 0.02, hMax = 0.1;
    double s1 = 0.0, s2 = 0.3;
    std::string formula = "0.02 + 0.1*s";
};

constexpr int kGridType = 2;

// Wartość profilu (tryb Profile) - wspólna dla Medusy i wykresu w GUI.
double profileH(const DensitySpec& d, double s);

// Obszar = suma figur z własnym h, potem zwykłe figury w kolejności listy (`a - b + c`),
// więc wycięcia z listy zwykłych figur wycinają też figury z własnym h.
// Obszary hybrydowe nie zmieniają kształtu obszaru, tylko sposób wypełnienia.
// Na końcu wykonywane są edycje lokalne (scene.edits) w kolejności listy.
// Rzuca std::runtime_error, gdy wzór jest błędny albo punktów byłoby więcej niż maxPoints.
PointCloud discretize(const Scene& scene, const DensitySpec& density, double maxPoints);

// Szybki szacunek przed uruchomieniem Medusy; 0 = nie da się oszacować
// (wzór, figury z własnym h, obszary hybrydowe - wtedy sprawdza dopiero discretize).
double estimatePointCount(const Scene& scene, const DensitySpec& density);

// Indeksy punktów chmury leżących w figurze (wnętrze i powierzchnia) - do podświetlania.
// Pusty wynik, gdy figury nie da się zbudować (np. brak pliku STL).
std::vector<int> pointsInShape(const ShapeGeometry& shape, const PointCloud& pc);




