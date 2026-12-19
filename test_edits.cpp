// Test edycji lokalnych: discretize() z listą scene.edits.
#include "Discretizer.h"
#include "LocalQuality.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
#include <set>
#include <tuple>

static int fails = 0;
static void check(bool ok, const char* what) {
    std::printf("   [%s] %s\n", ok ? " OK " : "BŁĄD", what);
    if (!ok) ++fails;
}
static double d3(const PointCloud& pc, int i, double x, double y, double z) {
    const double dx = pc.xyz[3*i] - x, dy = pc.xyz[3*i+1] - y, dz = pc.xyz[3*i+2] - z;
    return std::sqrt(dx*dx + dy*dy + dz*dz);
}
static double dd(const PointCloud& a, int i, const PointCloud& b, int j) {
    return d3(a, i, b.xyz[3*j], b.xyz[3*j+1], b.xyz[3*j+2]);
}
// Brute-force najbliższy punkt (chmury testowe są małe).
static double nearest(const PointCloud& pc, double x, double y, double z, int skip = -1) {
    double best = 1e300;
    for (int i = 0; i < pc.size(); ++i) if (i != skip) best = std::min(best, d3(pc, i, x, y, z));
    return best;
}
using Key = std::tuple<long long, long long, long long, int>;
static std::set<Key> keysOutside(const PointCloud& pc, const EditOp& op) {
    std::set<Key> s;
    for (int i = 0; i < pc.size(); ++i)
        if (d3(pc, i, op.cx, op.cy, op.cz) > op.r)
            s.insert({std::llround(pc.xyz[3*i]*1e9), std::llround(pc.xyz[3*i+1]*1e9),
                      std::llround(pc.xyz[3*i+2]*1e9), pc.type[i]});
    return s;
}
static ShapeSpec ball(double r) { ShapeSpec s; s.kind = ShapeKind::Ball; s.r = r; return s; }

// Sprawdzenia dla jednej edycji typu Refill / Remove.
static void verify(const char* name, const Scene& base, const EditOp& op, double hBase) {
    std::printf("\n=== %s ===\n", name);
    DensitySpec ds; ds.h = hBase;
    const PointCloud before = discretize(base, ds, 3e6);
    Scene sc = base; sc.edits.push_back(op);
    auto t0 = std::chrono::steady_clock::now();
    const PointCloud after = discretize(sc, ds, 3e6);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    int inBefore = 0, inAfter = 0, bndBefore = 0, bndAfter = 0;
    for (int i = 0; i < before.size(); ++i) {
        bndBefore += before.type[i] < 0;
        inBefore += before.type[i] > 0 && d3(before, i, op.cx, op.cy, op.cz) <= op.r;
    }
    for (int i = 0; i < after.size(); ++i) {
        bndAfter += after.type[i] < 0;
        inAfter += after.type[i] > 0 && d3(after, i, op.cx, op.cy, op.cz) <= op.r;
    }
    std::printf("   punkty: %d -> %d, wnętrze w kuli: %d -> %d, czas %.0f ms\n",
                before.size(), after.size(), inBefore, inAfter, ms);

    check(bndBefore == bndAfter, "punkty brzegowe nienaruszone (ta sama liczba)");
    check(keysOutside(before, op) == keysOutside(after, op),
          "punkty poza kulą identyczne jak bez edycji (pozycje i typy)");

    if (op.kind == EditKind::Remove) {
        check(inAfter == 0, "w kuli nie ma punktów wnętrza");
        return;
    }
    // Nowe punkty: wnętrze w kuli.
    double minNew = 1e300, worstNnErr = 0, sumNn = 0; int cnt = 0, outsideDomain = 0, wrongType = 0;
    for (int i = 0; i < after.size(); ++i) {
        if (after.type[i] <= 0 || d3(after, i, op.cx, op.cy, op.cz) > op.r) continue;
        const double nn = nearest(after, after.xyz[3*i], after.xyz[3*i+1], after.xyz[3*i+2], i);
        minNew = std::min(minNew, nn);
        sumNn += nn; ++cnt;
        wrongType += after.type[i] != 1;
        // obszar = kula r=1 w początku układu (wszystkie testy)
        outsideDomain += std::sqrt(after.xyz[3*i]*after.xyz[3*i] + after.xyz[3*i+1]*after.xyz[3*i+1] +
                                   after.xyz[3*i+2]*after.xyz[3*i+2]) > 1.0 + 1e-9;
    }
    std::printf("   nowe punkty: %d, d_min: min %.4f, śr. %.4f (h = %.4f)\n", cnt, minNew, sumNn / cnt, op.h);
    check(cnt > 0, "kula została wypełniona");
    check(outsideDomain == 0, "żaden nowy punkt nie wychodzi poza obszar");
    check(wrongType == 0, "nowe punkty mają typ 1 (wnętrze)");
    check(minNew > 0.85 * op.h, "brak punktów zbyt blisko siebie (d_min > 0,85 h)");
    check(std::abs(sumNn / cnt - op.h) < 0.1 * op.h, "średnie d_min w kuli ~ h (±10%)");

    // Dziury: losowe punkty w kuli (i w obszarze) - odległość do najbliższego punktu.
    std::mt19937 gen(7);
    std::uniform_real_distribution<double> u(-op.r, op.r);
    double hole = 0; int samples = 0;
    while (samples < 3000) {
        const double x = op.cx + u(gen), y = op.cy + u(gen), z = op.cz + u(gen);
        if (std::sqrt((x-op.cx)*(x-op.cx) + (y-op.cy)*(y-op.cy) + (z-op.cz)*(z-op.cz)) > op.r) continue;
        if (std::sqrt(x*x + y*y + z*z) > 1.0) continue;
        ++samples;
        hole = std::max(hole, nearest(after, x, y, z));
    }
    std::printf("   największa dziura w kuli: %.4f (%.2f h; przejście do starych punktów: do %.2f h)\n",
                hole, hole / op.h, std::max(hBase, op.h) / op.h);
    check(hole < 1.05 * std::max(hBase, op.h), "brak dziur większych niż odstęp punktów");

    // Powtarzalność
    const PointCloud again = discretize(sc, ds, 3e6);
    check(again.xyz == after.xyz, "wynik powtarzalny (to samo ziarno)");
}

int main() {
    Scene b; b.shapes.push_back(ball(1.0));

    EditOp a; a.kind = EditKind::Refill; a.cx = 0.3; a.r = 0.3; a.h = 0.025;
    verify("A: zagęszczenie w środku (h 0,05 -> 0,025)", b, a, 0.05);

    EditOp c = a; c.h = 0.1;
    verify("B: rozrzedzenie (h 0,05 -> 0,1)", b, c, 0.05);

    EditOp e; e.kind = EditKind::Refill; e.cx = 1.0; e.r = 0.25; e.h = 0.02;
    verify("C: kula na brzegu (środek = punkt brzegowy (1,0,0))", b, e, 0.05);

    EditOp f; f.kind = EditKind::Remove; f.cx = -0.4; f.r = 0.3;
    verify("D: usunięcie punktów w kuli", b, f, 0.05);

    // Kula większa niż odstęp punktów wokół (wymaga zarodka w środku)
    EditOp g; g.kind = EditKind::Refill; g.cx = 0.0; g.r = 0.45; g.h = 0.03;
    verify("E: duża kula, rzadkie punkty wokół (h 0,15 -> 0,03)", b, g, 0.15);

    // Hybryda: siatka w kuli zastąpiona punktami nieregularnymi
    {
        std::printf("\n=== F: edycja w strefie siatki hybrydowej ===\n");
        Scene hs = b;
        HybridShapeSpec hy; hy.kind = ShapeKind::Ball; hy.r = 1.0; hy.gridStep = 0.05; hy.layer = 0.15;
        hs.hybrids.push_back(hy);
        EditOp op; op.cx = 0.2; op.r = 0.25; op.h = 0.03;
        hs.edits.push_back(op);
        DensitySpec ds; ds.h = 0.05;
        const PointCloud pc = discretize(hs, ds, 3e6);
        int gridIn = 0, scatIn = 0, grid = 0;
        for (int i = 0; i < pc.size(); ++i) {
            grid += pc.type[i] == kGridType;
            if (d3(pc, i, op.cx, op.cy, op.cz) <= op.r) { gridIn += pc.type[i] == kGridType; scatIn += pc.type[i] == 1; }
        }
        std::printf("   siatka: %d punktów, w kuli: siatka %d, nieregularne %d\n", grid, gridIn, scatIn);
        check(gridIn == 0 && scatIn > 0, "w kuli siatka zastąpiona punktami nieregularnymi, poza nią zostaje");
    }

    // Dwie edycje w kolejności: druga nadpisuje część pierwszej
    {
        std::printf("\n=== G: dwie nakładające się edycje (kolejność) ===\n");
        Scene s2 = b;
        EditOp p1; p1.cx = 0.0; p1.r = 0.4; p1.h = 0.025;
        EditOp p2; p2.kind = EditKind::Remove; p2.cx = 0.3; p2.r = 0.2;
        s2.edits = {p1, p2};
        DensitySpec ds; ds.h = 0.05;
        const PointCloud pc = discretize(s2, ds, 3e6);
        int inP2 = 0, inP1only = 0;
        for (int i = 0; i < pc.size(); ++i) {
            if (pc.type[i] <= 0) continue;
            if (d3(pc, i, p2.cx, 0, 0) <= p2.r) ++inP2;
            else if (d3(pc, i, 0, 0, 0) <= p1.r) ++inP1only;
        }
        check(inP2 == 0 && inP1only > 0, "późniejsze usunięcie działa na wyniku wcześniejszego wypełnienia");
    }

    // Czas edycji przy dużej chmurze: zależy od kuli, nie od liczby punktów
    {
        std::printf("\n=== H: czas edycji w dużej chmurze ===\n");
        DensitySpec ds; ds.h = 0.02;
        auto t0 = std::chrono::steady_clock::now();
        const PointCloud big = discretize(b, ds, 3e6);
        const double t1 = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        Scene s3 = b; EditOp op; op.cx = 0.5; op.r = 0.1; op.h = 0.01; s3.edits.push_back(op);
        t0 = std::chrono::steady_clock::now();
        const PointCloud big2 = discretize(s3, ds, 3e6);
        const double t2 = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("   %d punktów: bez edycji %.0f ms, z edycją %.0f ms (+%.0f ms)\n",
                    big.size(), t1, t2, t2 - t1);
        check(t2 - t1 < 0.25 * t1, "edycja kosztuje ułamek czasu całego generowania");
    }

    // Najgorszy punkt (LocalQuality) - porównanie z liczeniem wprost
    {
        std::printf("\n=== I: findWorstPoint vs liczenie wprost ===\n");
        DensitySpec ds; ds.h = 0.08;
        const PointCloud pc = discretize(b, ds, 3e6);
        const int k = 12;
        double best = 1e9; int bi = -1;
        for (int i = 0; i < pc.size(); ++i) {
            if (pc.type[i] <= 0) continue;
            std::vector<double> d;
            for (int j = 0; j < pc.size(); ++j) if (j != i) d.push_back(dd(pc, i, pc, j));
            std::nth_element(d.begin(), d.begin() + (k - 1), d.end());
            const double dk = d[k - 1];
            const double d1 = *std::min_element(d.begin(), d.end());
            if (d1 / dk < best) { best = d1 / dk; bi = i; }
        }
        const WorstPoint w = findWorstPoint(pc, k);
        std::printf("   wprost: #%d %.5f, findWorstPoint: #%d %.5f\n", bi, best, w.index, w.ratio);
        check(w.index == bi && std::abs(w.ratio - best) < 1e-12, "ten sam punkt i ta sama wartość");
        const WorstPoint w2 = findWorstPoint(pc, k, {w.index}, 0.2);
        check(w2.index != w.index && d3(pc, w2.index, pc.xyz[3*w.index], pc.xyz[3*w.index+1], pc.xyz[3*w.index+2]) > 0.2,
              "\"Następny\" wskazuje inne miejsce (poza 0,2 od poprzedniego)");
    }

    // Błędne dane
    {
        std::printf("\n=== J: błędne parametry ===\n");
        Scene s4 = b; EditOp op; op.r = -1; s4.edits.push_back(op);
        DensitySpec ds; ds.h = 0.05;
        bool threw = false;
        try { discretize(s4, ds, 3e6); } catch (const std::exception& ex) { threw = true; std::printf("   %s\n", ex.what()); }
        check(threw, "ujemny promień -> czytelny błąd");
        s4.edits[0].r = 0.5; s4.edits[0].h = 1e-4; threw = false;
        try { discretize(s4, ds, 3e6); } catch (const std::exception& ex) { threw = true; std::printf("   %s\n", ex.what()); }
        check(threw, "za małe h -> błąd o liczbie punktów zamiast zawieszenia");
    }

    std::printf("\nBŁĘDÓW: %d\n", fails);
    return fails ? 1 : 0;
}
