#pragma once
#include <array>
#include <cmath>
#include <cstring>

namespace r5physics {
using Point = std::array<double, 3>;
using Tensor = std::array<Point, 3>;

// Apex relocatable PHY uses (model Z, model X, model Y), still in inches.
inline Point ToPhysics(const Point& p) { return {p[2], p[0], p[1]}; }

struct Moments {
    double volume = 0;
    Point first{};
    Tensor second{};
    void Triangle(const Point& a, const Point& b, const Point& c) {
        const double v = (a[0]*(b[1]*c[2]-b[2]*c[1]) +
            a[1]*(b[2]*c[0]-b[0]*c[2]) + a[2]*(b[0]*c[1]-b[1]*c[0])) / 6.;
        volume += v;
        for (int i=0; i<3; ++i) {
            first[i] += v*(a[i]+b[i]+c[i])/4.;
            for (int j=0; j<3; ++j)
                second[i][j] += v*((a[i]+b[i]+c[i])*(a[j]+b[j]+c[j]) +
                    a[i]*a[j]+b[i]*b[j]+c[i]*c[j])/20.;
        }
    }
    void Convex(const Moments& m) {
        const double sign = m.volume < 0 ? -1. : 1.;
        volume += sign*m.volume;
        for (int i=0; i<3; ++i) {
            first[i] += sign*m.first[i];
            for (int j=0; j<3; ++j) second[i][j] += sign*m.second[i][j];
        }
    }
    bool UnitInertia(const Point& massCenter, Tensor& inertia) const {
        if (!(volume > 1e-10) || !std::isfinite(volume)) return false;
        Tensor covariance{};
        double trace = 0;
        for (int i=0; i<3; ++i) {
            for (int j=0; j<3; ++j)
                covariance[i][j] = second[i][j]/volume - massCenter[i]*first[j]/volume -
                    massCenter[j]*first[i]/volume + massCenter[i]*massCenter[j];
            trace += covariance[i][i];
        }
        for (int i=0; i<3; ++i) for (int j=0; j<3; ++j) {
            inertia[i][j] = (i==j ? trace : 0.) - covariance[i][j];
            if (!std::isfinite(inertia[i][j])) return false;
        }
        const double minor = inertia[0][0]*inertia[1][1]-inertia[0][1]*inertia[1][0];
        const double determinant = inertia[0][0]*(inertia[1][1]*inertia[2][2]-inertia[1][2]*inertia[2][1]) -
            inertia[0][1]*(inertia[1][0]*inertia[2][2]-inertia[1][2]*inertia[2][0]) +
            inertia[0][2]*(inertia[1][0]*inertia[2][1]-inertia[1][1]*inertia[2][0]);
        return inertia[0][0] > 0 && minor > 0 && determinant > 0;
    }
};

inline void WriteInertia(unsigned char* solid, const Tensor& inertia) {
    // Three float3 rows with16-byte stride. Diagonal is +48,+68,+88.
    for (int i=0; i<3; ++i) for (int j=0; j<3; ++j) {
        const float value = static_cast<float>(inertia[i][j]);
        std::memcpy(solid+48+16*i+4*j, &value, sizeof(value));
    }
}
}
