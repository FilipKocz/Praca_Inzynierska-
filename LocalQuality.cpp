#include "LocalQuality.h"
#include <algorithm>
#include <cmath>
#include <queue>
#include <unordered_map>
#include <vector>

namespace {

// Siatka kubełkowa: punkt -> sześcian o boku cell. k najbliższych szukamy w coraz
// większych "pierścieniach" kubełków wokół punktu.
class BucketGrid {
public:
    BucketGrid(const std::vector<double>& xyz, double cell) : xyz_(xyz), cell_(cell) {
        const int n = static_cast<int>(xyz.size() / 3);
        for (int i = 0; i < n; ++i) buckets_[key(cellOf(i, 0), cellOf(i, 1), cellOf(i, 2))].push_back(i);
    }

    // Odległości do k najbliższych sąsiadów punktu i (bez niego samego), rosnąco.
    std::vector<double> knn(int i, int k) const {
        const int ci = cellOf(i, 0), cj = cellOf(i, 1), ck = cellOf(i, 2);
        std::priority_queue<double> heap;   // kwadraty odległości, największa na szczycie
        for (int ring = 0; ring < 64; ++ring) {
            for (int a = ci - ring; a <= ci + ring; ++a)
                for (int b = cj - ring; b <= cj + ring; ++b)
                    for (int c = ck - ring; c <= ck + ring; ++c) {
                        if (std::max({std::abs(a - ci), std::abs(b - cj), std::abs(c - ck)}) != ring)
                            continue;   // tylko nowa "skorupa" kubełków
                        const auto it = buckets_.find(key(a, b, c));
                        if (it == buckets_.end()) continue;
                        for (int j : it->second) {
                            if (j == i) continue;
                            const double d2 = dist2(i, j);
                            if (static_cast<int>(heap.size()) < k) heap.push(d2);
                            else if (d2 < heap.top()) { heap.pop(); heap.push(d2); }
                        }
                    }
            // Punkty spoza przejrzanych kubełków są dalej niż ring * cell.
            if (static_cast<int>(heap.size()) == k && heap.top() <= std::pow(ring * cell_, 2)) break;
        }
        std::vector<double> d;
        while (!heap.empty()) { d.push_back(std::sqrt(heap.top())); heap.pop(); }
        std::reverse(d.begin(), d.end());
        return d;
    }

private:
    int cellOf(int i, int axis) const { return static_cast<int>(std::floor(xyz_[3 * i + axis] / cell_)); }
    static long long key(int a, int b, int c) {
        return (static_cast<long long>(a + (1 << 20)) << 42) |
               (static_cast<long long>(b + (1 << 20)) << 21) |
               static_cast<long long>(c + (1 << 20));
    }
    double dist2(int i, int j) const {
        const double dx = xyz_[3*i] - xyz_[3*j], dy = xyz_[3*i+1] - xyz_[3*j+1],
                     dz = xyz_[3*i+2] - xyz_[3*j+2];
        return dx * dx + dy * dy + dz * dz;
    }

    const std::vector<double>& xyz_;
    double cell_;
    std::unordered_map<long long, std::vector<int>> buckets_;
};

}  // namespace

WorstPoint findWorstPoint(const PointCloud& pc, int k, const std::vector<int>& skip,
                          double skipRadius) {
    WorstPoint worst;
    const int n = pc.size();
    k = std::max(1, k);
    if (n <= k) return worst;

    // Bok kubełka ~ typowa odległość między punktami (mediana d_min).
    double cell = 0.0;
    if (!pc.nnDist.empty()) {
        std::vector<double> nn = pc.nnDist;
        std::nth_element(nn.begin(), nn.begin() + n / 2, nn.end());
        cell = nn[n / 2];
    }
    if (!(cell > 0.0)) cell = 1e-3;
    const BucketGrid grid(pc.xyz, 2.0 * cell);

    auto skipped = [&](int i) {
        for (int s : skip) {
            if (s < 0 || s >= n) continue;
            const double dx = pc.xyz[3*i] - pc.xyz[3*s], dy = pc.xyz[3*i+1] - pc.xyz[3*s+1],
                         dz = pc.xyz[3*i+2] - pc.xyz[3*s+2];
            if (dx * dx + dy * dy + dz * dz <= skipRadius * skipRadius) return true;
        }
        return false;
    };

    for (int i = 0; i < n; ++i) {
        if (pc.type[i] <= 0 || skipped(i)) continue;
        const std::vector<double> d = grid.knn(i, k);
        if (static_cast<int>(d.size()) < k || !(d.back() > 0.0)) continue;
        const double ratio = d.front() / d.back();
        if (worst.index < 0 || ratio < worst.ratio) {
            worst.index = i;
            worst.ratio = ratio;
            worst.dMin = d.front();
            worst.dMax = d.back();
            double sum = 0.0;
            for (double v : d) sum += v;
            worst.dMean = sum / d.size();
        }
    }
    return worst;
}
