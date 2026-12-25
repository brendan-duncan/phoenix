#pragma once

#include <cmath>

namespace painted3d {

struct Vec3
{
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;

    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(double k) const { return {x * k, y * k, z * k}; }
    bool operator==(const Vec3& o) const { return x == o.x && y == o.y && z == o.z; }
};
inline double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double length(const Vec3& a) { return std::sqrt(dot(a, a)); }
inline Vec3 normalized(const Vec3& a)
{
    const double l = length(a);
    return l > 0.0 ? a * (1.0 / l) : Vec3{0.0, 1.0, 0.0};
}
inline Vec3 mix(const Vec3& a, const Vec3& b, double t) { return a + (b - a) * t; }

struct Matrix
{
    /// Column-major, as glTF writes it.
    double m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

    /// Moved to \a move, turned by the quaternion \a turn (x, y, z, w) and
    /// sized by \a size, the size first.
    static Matrix of(const Vec3& move, const double (&turn)[4], const Vec3& size)
    {
        const double x = turn[0];
        const double y = turn[1];
        const double z = turn[2];
        const double w = turn[3];
        const double r[9] = {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 2 * (x * y - z * w),
            1 - 2 * (x * x + z * z), 2 * (y * z + x * w), 2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)};
        const double sizes[3] = {size.x, size.y, size.z};
        Matrix out;
        for (int c = 0; c < 3; ++c)
            for (int k = 0; k < 3; ++k)
                out.m[c * 4 + k] = r[c * 3 + k] * sizes[c];
        out.m[12] = move.x;
        out.m[13] = move.y;
        out.m[14] = move.z;
        return out;
    }
    Vec3 map(const Vec3& p) const
    {
        return {m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
            m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
    }
    Matrix operator*(const Matrix& o) const
    {
        Matrix out;
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r)
            {
                out.m[c * 4 + r] = 0.0;
                for (int k = 0; k < 4; ++k)
                    out.m[c * 4 + r] += m[k * 4 + r] * o.m[c * 4 + k];
            }
        return out;
    }
    double determinant() const
    {
        return dot(Vec3{m[0], m[1], m[2]}, cross(Vec3{m[4], m[5], m[6]}, Vec3{m[8], m[9], m[10]}));
    }
};

} // namespace painted3d
