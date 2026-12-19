#include "Discretizer.h"
// Zamiast Medusa_fwd.hpp, który wciąga moduł HDF5:
#include <medusa/bits/types/Vec.hpp>
#include <medusa/bits/domains/DomainDiscretization.hpp>
#include <medusa/bits/domains/DomainShape.hpp>
#include <medusa/bits/domains/BoxShape.hpp>
#include <medusa/bits/domains/BallShape.hpp>
#include <medusa/bits/domains/ShapeUnion.hpp>
#include <medusa/bits/domains/ShapeDifference.hpp>
#include <medusa/bits/domains/PolyhedronShape.hpp>
#include <medusa/bits/domains/GeneralFill.hpp>
#include <medusa/bits/spatial_search/KDTree.hpp>
#include <medusa/bits/spatial_search/KDTreeMutable.hpp>
#include "HybridFill.hpp"   // katalog hybrid/ (CMakeLists.txt), te same pliki co w test_hybrid

#include "CylinderShape.h"
#include "Density.h"
#include "MeshIO.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <random>
#include <sstream>
#include <stdexcept>

using namespace mm;

namespace {

std::unique_ptr<DomainShape<Vec3d>> makeShape(const ShapeGeometry& s) {
    const Vec3d c(s.cx, s.cy, s.cz);
    switch (s.kind) {
    case ShapeKind::Box: {
        Vec3d lo = c, hi = c;
        for (int i = 0; i < 3; ++i) { lo[i] -= s.r; hi[i] += s.r; }
        return std::make_unique<BoxShape<Vec3d>>(lo, hi);
    }
    case ShapeKind::Ball:
        return std::make_unique<BallShape<Vec3d>>(c, s.r);
    case ShapeKind::Cylinder:
        return std::make_unique<dv::CylinderShape>(c, s.r, s.height, s.axis);
    case ShapeKind::Mesh: {
        // Plik czyta CGAL (Medusa sama czyta tylko OFF i binarny STL).
        Mesh mesh;
        std::string error;
        if (!loadMesh(s.file, s.r, s.cx, s.cy, s.cz, mesh, error))
            throw std::runtime_error(error);
        return std::make_unique<PolyhedronShape<Vec3d>>(mesh);
    }
    }
    return nullptr;
}

// Szacunek N ~ objętość * średnia z 1/h^3 po losowych punktach obszaru.
// Robiony przed GeneralFill, bo tego wypełniania nie da się przerwać.
void checkPointCount(const DomainShape<Vec3d>& domain,
                     const std::function<double(const Vec3d&)>& h,
                     int boundaryCount, double maxPoints) {
    const auto [lo, hi] = domain.bbox();
    const double boxVolume = (hi[0] - lo[0]) * (hi[1] - lo[1]) * (hi[2] - lo[2]);
    std::mt19937 gen(7);
    std::uniform_real_distribution<double> u(0.0, 1.0);
    const int samples = 20000;
    double sum = 0.0;
    for (int i = 0; i < samples; ++i) {
        Vec3d p;
        for (int k = 0; k < 3; ++k) p[k] = lo[k] + u(gen) * (hi[k] - lo[k]);
        if (domain.contains(p)) sum += 1.0 / std::pow(h(p), 3);
    }
    const double estimate = boundaryCount + boxVolume * sum / samples;
    if (estimate > maxPoints) {
        std::ostringstream msg;
        msg.precision(2);
        msg << std::fixed << "Za dużo punktów (ok. " << estimate / 1e6
            << " mln). Zwiększ h albo zmniejsz bryły.";
        throw std::runtime_error(msg.str());
    }
}

// Medusa przy odejmowaniu (DomainDiscretization::subtract) dodaje węzły brzegu wycinanej
// bryły, które leżą w pierwszej bryle *razem z marginesem*. Gdy bryły mają wspólną ścianę
// (np. dwa sześciany o tym samym boku), węzły tej ściany przechodzą test, choć obszaru po
// żadnej stronie już nie ma - zostaje "brzeg o zerowej grubości".
// Prawdziwy węzeł brzegowy ma obszar tuż pod sobą (p - eps*n) i nie ma go tuż nad sobą (p + eps*n).
void removeDegenerateBoundary(DomainDiscretization<Vec3d>& d, const DomainShape<Vec3d>& domain) {
    if (!domain.hasContains()) return;
    const auto [lo, hi] = domain.bbox();
    const double eps = 1e-6 * (hi - lo).norm();   // >> margines Medusy (1e-10)
    Range<int> toRemove;
    for (int i = 0; i < d.size(); ++i) {
        if (d.type(i) >= 0) continue;
        const Vec3d& p = d.pos(i);
        const Vec3d& n = d.normal(i);
        if (!domain.contains(p - eps * n) || domain.contains(p + eps * n))
            toRemove.push_back(i);
    }
    if (!toRemove.empty()) d.removeNodes(toRemove);
}

// Edycje lokalne - wykonywane po wypełnieniu wnętrza, w kolejności listy.
// Każda edycja najpierw usuwa punkty wnętrza z kuli (brzeg zostaje). Przy Refill kula
// jest potem wypełniana od nowa algorytmem GeneralFill ze stałym odstępem op.h:
//  - frontem startowym są istniejące punkty z otoczenia kuli (r + 2h od środka),
//    więc nowe punkty zachowują odstęp od punktów poza kulą i od brzegu,
//  - kandydaci są przyjmowani tylko w kuli i w obszarze (własna funkcja contains),
//  - wypełniana jest osobna, mała struktura `local`, a nie cała dyskretyzacja -
//    GeneralFill przechodzi po wszystkich punktach struktury, więc czas edycji
//    zależy od wielkości kuli, a nie od liczby wszystkich punktów.
void applyEdits(DomainDiscretization<Vec3d>& d, const DomainShape<Vec3d>& shape,
                const std::vector<EditOp>& edits, double maxPoints) {
    for (size_t e = 0; e < edits.size(); ++e) {
        const EditOp& op = edits[e];
        const std::string name = "Edycja nr " + std::to_string(e + 1) + ": ";
        if (!(op.r > 0.0)) throw std::runtime_error(name + "promień musi być dodatni.");
        if (op.kind == EditKind::Refill && !(op.h > 0.0))
            throw std::runtime_error(name + "h musi być dodatnie.");
        const Vec3d c(op.cx, op.cy, op.cz);

        // 1. Usunięcie punktów wnętrza z kuli (typ > 0: rozrzucone i siatka).
        Range<int> inside;
        for (int i = 0; i < d.size(); ++i)
            if (d.type(i) > 0 && (d.pos(i) - c).norm() <= op.r) inside.push_back(i);
        if (!inside.empty()) d.removeNodes(inside);
        if (op.kind == EditKind::Remove) continue;

        // Kula w obszarze nie może dodać więcej punktów niż jej objętość / h^3.
        const double added = 4.0 / 3.0 * M_PI * std::pow(op.r / op.h, 3);
        if (d.size() + added > maxPoints) {
            std::ostringstream msg;
            msg << name << "za dużo punktów (ok. " << static_cast<long>(added)
                << " w kuli). Zwiększ h albo zmniejsz promień.";
            throw std::runtime_error(msg.str());
        }

        // 2. Lokalna struktura: punkty z otoczenia kuli jako front startowy.
        DomainDiscretization<Vec3d> local(shape);
        const double reach = op.r + 2.0 * op.h;
        for (int i = 0; i < d.size(); ++i)
            if ((d.pos(i) - c).norm() <= reach) local.addInternalNode(d.pos(i), 1);
        const int fixedCount = local.size();

        auto inEdit = [&](const Vec3d& p) {
            return (p - c).norm() <= op.r && shape.contains(p);
        };
        // Zarodek w kuli: bez niego kula większa niż odstęp punktów wokół niej
        // mogłaby zostać pusta (front z zewnątrz sięga tylko na odległość h).
        // Najpierw środek, a gdy leży poza obszarem lub za blisko punktu brzegowego
        // (np. kliknięto punkt brzegowy) - losowy punkt kuli.
        auto freeSpot = [&](const Vec3d& p) {
            if (!inEdit(p)) return false;
            for (int i = 0; i < fixedCount; ++i)
                if ((local.pos(i) - p).norm() < op.h) return false;
            return true;
        };
        if (freeSpot(c)) {
            local.addInternalNode(c, 1);
        } else {
            std::mt19937 gen(4242 + static_cast<int>(e));
            std::uniform_real_distribution<double> u(-op.r, op.r);
            for (int tries = 0; tries < 5000; ++tries) {
                const Vec3d p = c + Vec3d(u(gen), u(gen), u(gen));
                if (freeSpot(p)) { local.addInternalNode(p, 1); break; }
            }
        }

        KDTreeMutable<Vec3d> tree;
        GeneralFill<Vec3d> fill;
        fill.seed(1000 + static_cast<int>(e));
        fill.maxPoints(static_cast<int>(maxPoints));
        fill(local, op.h, tree, inEdit, 1);

        // 3. Nowe punkty (za punktami frontu startowego) trafiają do dyskretyzacji.
        //    Zarodek też jest nowym punktem - leży za fixedCount.
        for (int i = fixedCount; i < local.size(); ++i) d.addInternalNode(local.pos(i), 1);
    }
}

}  // namespace

PointCloud discretize(const Scene& scene, const DensitySpec& density, double maxPoints) {
    // Figury tworzące obszar (zwykłe + z własnym h). Osobno, żeby potem policzyć,
    // w ilu bryłach leży punkt. added[i] = false dla figur wycinanych.
    std::vector<std::unique_ptr<DomainShape<Vec3d>>> parts;
    std::vector<bool> added;
    for (const ZoneShapeSpec& z : scene.zones) {
        parts.push_back(makeShape(z));
        added.push_back(true);
    }
    for (const ShapeSpec& s : scene.shapes) {
        parts.push_back(makeShape(s));
        added.push_back(!s.subtract);
    }
    if (parts.empty()) return {};

    // Najpierw suma figur z własnym h, potem zwykłe figury w kolejności listy.
    // ShapeUnion / ShapeDifference kopiują argumenty, więc domain można nadpisać.
    std::unique_ptr<DomainShape<Vec3d>> domain;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (added[i]) {
            if (!domain) domain.reset(parts[i]->clone());
            else domain = std::make_unique<ShapeUnion<Vec3d>>(*domain, *parts[i]);
        } else if (domain) {
            domain = std::make_unique<ShapeDifference<Vec3d>>(*domain, *parts[i]);
        }
    }
    if (!domain) return {};

    // Obszary hybrydowe: tylko kształty do testu contains(), nie wchodzą do obszaru.
    std::vector<std::unique_ptr<DomainShape<Vec3d>>> hybridParts;
    for (const HybridShapeSpec& hs : scene.hybrids) {
        if (!(hs.gridStep > 0.0)) throw std::runtime_error("Krok siatki musi być dodatni.");
        hybridParts.push_back(makeShape(hs));
    }

    const DensityFunction h = makeDensity(density, scene.zones);

    // Na brzegu s = 0.
    DomainDiscretization<Vec3d> d = domain->discretizeBoundaryWithDensity(
        [&](const Vec3d& p) { return h(p[0], p[1], p[2], 0.0); });
    if (d.size() == 0) return {};


    //Usuwa punkty na współnych ścianach
    removeDegenerateBoundary(d, *domain);
    if (d.size() == 0) return {};

    // s(p) = odległość do najbliższego punktu brzegu (drzewo KD z Medusy).
    // Działa dla każdego kształtu, także STL i wycięć; błąd s jest rzędu h przy brzegu.
    // Drzewo kopiuje punkty, więc węzły dodawane przez GeneralFill go nie zmieniają.
    const KDTree<Vec3d> boundaryTree(d.positions());
    const auto boundaryDist = [&](const Vec3d& p) {
        return std::sqrt(boundaryTree.query(p).second[0]);
    };
    const std::function<double(const Vec3d&)> hFill = [&](const Vec3d& p) {
        return h(p[0], p[1], p[2], boundaryDist(p));
    };

    if (hybridParts.empty()) {
        checkPointCount(*domain, hFill, d.size(), maxPoints);
        GeneralFill<Vec3d> fill;
        fill.seed(42);
        fill(d, hFill, 1);
    } else {
        // Siatka tylko wewnątrz obszarów hybrydowych i dalej od brzegu obszaru niż ich warstwa;
        // reszta (także warstwa przy brzegu w obszarze hybrydowym) - punkty rozrzucone z h.
        // HybridFill bierze krok siatki z h, więc w siatce podajemy h = krok siatki.
        // Gdy obszary hybrydowe nachodzą na siebie, wygrywa niższy na liście.
        const auto gridRegion = [&](const Vec3d& p) -> const HybridShapeSpec* {
            for (size_t i = hybridParts.size(); i-- > 0;) {
                if (!hybridParts[i]->contains(p)) continue;
                const HybridShapeSpec& hs = scene.hybrids[i];
                const double layer = std::max(hs.layer, hs.gridStep);
                return boundaryDist(p) > layer ? &hs : nullptr;
            }
            return nullptr;
        };
        const auto isGrid = [&](const Vec3d& p) { return gridRegion(p) != nullptr; };
        const std::function<double(const Vec3d&)> hHybrid = [&](const Vec3d& p) {
            const HybridShapeSpec* hs = gridRegion(p);
            return hs ? hs->gridStep : hFill(p);
        };
        checkPointCount(*domain, hHybrid, d.size(), maxPoints);
        HybridFill<Vec3d> fill;
        fill.seed(42);
        fill.maxPoints(static_cast<int>(maxPoints));
        fill(d, hHybrid, isGrid, 1, kGridType);   // 1 = rozrzucone, kGridType = regularne
    }

    applyEdits(d, *domain, scene.edits, maxPoints);

    PointCloud pc;
    const int n = d.size();
    pc.xyz.reserve(3 * n);
    pc.type.reserve(n);
    pc.normals.reserve(3 * n);
    pc.overlap.reserve(n);
    for (int i = 0; i < n; ++i) {
        const Vec3d& p = d.pos(i);
        pc.xyz.push_back(p[0]);
        pc.xyz.push_back(p[1]);
        pc.xyz.push_back(p[2]);
        pc.type.push_back(d.type(i));

        // Medusa trzyma normalne tylko dla węzłów brzegowych (type < 0).
        const Vec3d nrm = d.type(i) < 0 ? d.normal(i) : Vec3d(0.0, 0.0, 0.0);
        pc.normals.push_back(nrm[0]);
        pc.normals.push_back(nrm[1]);
        pc.normals.push_back(nrm[2]);

        // Tylko bryły dodawane - wycinane nie tworzą części wspólnej.
        int count = 0;
        for (size_t k = 0; k < parts.size(); ++k)
            if (added[k] && parts[k]->contains(p)) ++count;
        pc.overlap.push_back(count);
    }

    // d_min(i): drzewo ze wszystkich punktów; pytamy o 2 najbliższe,
    // bo pierwszym jest sam punkt (odległość 0).
    if (n >= 2) {
        const KDTree<Vec3d> allTree(d.positions());
        pc.nnDist.resize(n);
        for (int i = 0; i < n; ++i)
            pc.nnDist[i] = std::sqrt(allTree.query(d.pos(i), 2).second[1]);
    }
    return pc;
}

std::vector<int> pointsInShape(const ShapeGeometry& shape, const PointCloud& pc) {
    std::vector<int> result;
    std::unique_ptr<DomainShape<Vec3d>> s;
    try {
        s = makeShape(shape);
    } catch (const std::exception&) {
        return result;
    }
    if (!s) return result;

    // Mały margines, żeby punkty brzegu leżące na powierzchni figury też się liczyły.
    const auto [lo, hi] = s->bbox();
    const double tol = 1e-7 * std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 1e-12});
    s->setMargin(tol);

    for (int i = 0; i < pc.size(); ++i) {
        const Vec3d p(pc.xyz[3*i], pc.xyz[3*i+1], pc.xyz[3*i+2]);
        bool inBox = true;   // szybkie odrzucenie poza prostopadłościanem otaczającym
        for (int k = 0; k < 3; ++k)
            if (p[k] < lo[k] - tol || p[k] > hi[k] + tol) inBox = false;
        if (!inBox) continue;
        bool in = s->contains(p);
        // Siatka STL ignoruje margines: punkt brzegu przesuwamy minimalnie wzdłuż normalnej
        // (w obie strony - przy wycięciu normalna obszaru wskazuje do wnętrza figury).
        if (!in && pc.type[i] < 0 && pc.normals.size() == pc.xyz.size()) {
            const Vec3d n(pc.normals[3*i], pc.normals[3*i+1], pc.normals[3*i+2]);
            const double step = 100.0 * tol;
            in = s->contains(p - step * n) || s->contains(p + step * n);
        }
        if (in) result.push_back(i);
    }
    return result;
}
