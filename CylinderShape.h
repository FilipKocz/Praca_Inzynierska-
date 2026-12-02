#pragma once
// Walec dla Medusy (Medusa go nie ma). axis: 0 = x, 1 = y, 2 = z.

#include <medusa/bits/types/Vec.hpp>
#include <medusa/bits/domains/DomainShape.hpp>
#include <medusa/bits/domains/DomainDiscretization.hpp>
#include <medusa/bits/domains/BallShape.hpp>
#include <medusa/bits/domains/BoxShape.hpp>
#include <medusa/bits/domains/GeneralFill.hpp>
#include <medusa/bits/domains/GeneralSurfaceFill.hpp>
#include <medusa/bits/spatial_search/KDTreeMutable.hpp>

#include <cmath>
#include <ostream>

namespace dv {

class CylinderShape : public mm::DomainShape<mm::Vec3d> {
public:
    using vec_t = mm::Vec3d;
    using vec2_t = mm::Vec2d;

    CylinderShape(const vec_t& center, double radius, double height, int axis)
        : c_(center), r_(radius), hh_(0.5 * height), axis_(axis) {}

    bool contains(const vec_t& p) const override {
        const vec_t q = toLocal(p - c_);
        const double rr = r_ + margin();
        return q[0] * q[0] + q[1] * q[1] <= rr * rr && std::abs(q[2]) <= hh_ + margin();
    }

    std::pair<vec_t, vec_t> bbox() const override {
        const vec_t ext = toWorld(vec_t(r_, r_, hh_));
        return {c_ - ext, c_ + ext};
    }

    CylinderShape* clone() const override { return new CylinderShape(*this); }

    std::ostream& print(std::ostream& os) const override {
        return os << "Cylinder: center " << c_.transpose() << ", radius " << r_
                  << ", height " << 2 * hh_ << ", axis " << "xyz"[axis_];
    }

    mm::DomainDiscretization<vec_t> discretizeBoundaryWithDensity(
            const std::function<double(vec_t)>& dr, int type) const override {
        if (type == 0) type = -1;
        mm::DomainDiscretization<vec_t> d(*this);

        // Podstawy: koło 2D wypełnione GeneralFill, jego brzeg to krawędź walca.
        mm::BallShape<vec2_t> disk(vec2_t(0.0, 0.0), r_);
        for (int side : {-1, 1}) {
            const double w = side * hh_;
            auto h2 = [&](const vec2_t& v) { return dr(point(v[0], v[1], w)); };
            mm::GeneralFill<vec2_t> fill;
            fill.seed(side > 0 ? 1 : 2).proximityTolerance(0.99);
            auto d2 = disk.discretizeWithDensity(h2, fill);
            const vec_t axisNormal = toWorld(vec_t(0, 0, side));
            for (int i : d2.interior()) {
                const vec2_t v = d2.pos(i);
                d.addBoundaryNode(point(v[0], v[1], w), type, axisNormal);
            }
            for (int i : d2.boundary()) {   // normalna krawędzi: średnia boku i podstawy
                const vec2_t v = d2.pos(i);
                const vec_t n = toWorld(vec_t(v[0] / r_, v[1] / r_, side)).normalized();
                d.addBoundaryNode(point(v[0], v[1], w), type, n);
            }
        }

        // Bok z parametryzacji (phi, w). GeneralSurfaceFill sprawdza odległość w 3D,
        // więc nie dubluje punktów na szwie phi = 0 / 2pi ani przy krawędziach.
        auto param = [&](const vec2_t& t) {
            return point(r_ * std::cos(t[0]), r_ * std::sin(t[0]), t[1]);
        };
        auto jacobian = [&](const vec2_t& t) {
            Eigen::Matrix<double, 3, 2> jm;
            jm.col(0) = toWorld(vec_t(-r_ * std::sin(t[0]), r_ * std::cos(t[0]), 0.0));
            jm.col(1) = toWorld(vec_t(0.0, 0.0, 1.0));
            return jm;
        };
        mm::BoxShape<vec2_t> paramBox(vec2_t(0.0, -hh_), vec2_t(2 * M_PI, hh_));
        mm::DomainDiscretization<vec2_t> paramDomain(paramBox);
        mm::KDTreeMutable<vec_t> tree(d.positions());
        mm::GeneralSurfaceFill<vec_t, vec2_t> surfaceFill;
        surfaceFill.seed(3).proximityTolerance(0.99);
        const int firstSide = d.size();
        surfaceFill(d, paramDomain, param, jacobian, dr, tree, type);

        // Normalna z parametryzacji może wskazywać do środka - ustawiamy radialną.
        for (int i = firstSide; i < d.size(); ++i) {
            vec_t q = toLocal(d.pos(i) - c_);
            q[2] = 0.0;
            d.normal(i) = toWorld(q).normalized();
        }
        return d;
    }

private:
    // Układ lokalny (u, v, w), w wzdłuż osi walca.
    vec_t toWorld(const vec_t& q) const {
        vec_t p;
        p[axis_] = q[2];
        p[(axis_ + 1) % 3] = q[0];
        p[(axis_ + 2) % 3] = q[1];
        return p;
    }
    vec_t toLocal(const vec_t& p) const {
        return vec_t(p[(axis_ + 1) % 3], p[(axis_ + 2) % 3], p[axis_]);
    }
    vec_t point(double u, double v, double w) const { return c_ + toWorld(vec_t(u, v, w)); }

    vec_t c_;
    double r_, hh_;
    int axis_;
};

}  // namespace dv
