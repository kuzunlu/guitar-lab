#include "Midi/MusicGlyphs.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace gl::glyphs
{
    namespace
    {
        constexpr double kPi = 3.14159265358979323846;

        std::string num (double v)
        {
            char b[24];
            std::snprintf (b, sizeof b, "%.2f", v);
            return b;
        }

        // Writes a path given in staff spaces, placed at (ox, oy) with s points per staff space.
        struct Pen
        {
            std::string& out;
            double ox, oy, s;

            std::string at (double u, double v) const { return num (ox + u * s) + " " + num (oy + v * s) + " "; }
            void m (double u, double v) { out += at (u, v) + "m "; }
            void l (double u, double v) { out += at (u, v) + "l "; }
            void c (double u1, double v1, double u2, double v2, double u3, double v3) { out += at (u1, v1) + at (u2, v2) + at (u3, v3) + "c "; }
            void close() { out += "h "; }
            void fill() { out += "f\n"; }
            void fillEvenOdd() { out += "f*\n"; }
        };

        // A closed ellipse: centre, half axes, turned by deg degrees.
        void ellipse (Pen& p, double cx, double cy, double a, double b, double deg)
        {
            const double t = deg * kPi / 180.0, ca = std::cos (t), sa = std::sin (t);
            auto pt = [&] (double g, double& u, double& v)
            {
                u = cx + a * std::cos (g) * ca - b * std::sin (g) * sa;
                v = cy + a * std::cos (g) * sa + b * std::sin (g) * ca;
            };
            auto dir = [&] (double g, double& u, double& v)
            {
                u = -a * std::sin (g) * ca - b * std::cos (g) * sa;
                v = -a * std::sin (g) * sa + b * std::cos (g) * ca;
            };
            const double k = 0.5522847498;
            double x0, y0;
            pt (0.0, x0, y0);
            p.m (x0, y0);
            for (int q = 0; q < 4; ++q)
            {
                const double g0 = q * kPi / 2.0, g1 = g0 + kPi / 2.0;
                double xa, ya, xb, yb, da, ea, db, eb;
                pt (g0, xa, ya);
                pt (g1, xb, yb);
                dir (g0, da, ea);
                dir (g1, db, eb);
                p.c (xa + k * da, ya + k * ea, xb - k * db, yb - k * eb, xb, yb);
            }
            p.close();
        }

        void polygon (Pen& p, std::initializer_list<std::pair<double, double>> pts)
        {
            bool first = true;
            for (auto [u, v] : pts)
            {
                if (first) p.m (u, v); else p.l (u, v);
                first = false;
            }
            p.close();
        }

        // A straight bar of a given vertical thickness from (u1, v1) to (u2, v2) (centre line).
        void slantedBar (Pen& p, double u1, double v1, double u2, double v2, double thick)
        {
            polygon (p, { { u1, v1 - thick / 2 }, { u2, v2 - thick / 2 }, { u2, v2 + thick / 2 }, { u1, v1 + thick / 2 } });
        }

        // A stroke of changing width through key points (a smooth Catmull-Rom curve), filled.
        struct Key { double x, y, w; };

        void ribbon (Pen& p, const std::vector<Key>& k, int steps = 12)
        {
            std::vector<std::pair<double, double>> left, right;
            const int n = (int) k.size();
            for (int i = 0; i + 1 < n; ++i)
            {
                const Key& a = k[(size_t) std::max (0, i - 1)];
                const Key& b = k[(size_t) i];
                const Key& c = k[(size_t) i + 1];
                const Key& d = k[(size_t) std::min (n - 1, i + 2)];
                for (int s = i == 0 ? 0 : 1; s <= steps; ++s)
                {
                    const double t = s / (double) steps, t2 = t * t, t3 = t2 * t;
                    auto pos = [&] (double pa, double pb, double pc, double pd)
                    {
                        return 0.5 * (2 * pb + (-pa + pc) * t + (2 * pa - 5 * pb + 4 * pc - pd) * t2 + (-pa + 3 * pb - 3 * pc + pd) * t3);
                    };
                    auto der = [&] (double pa, double pb, double pc, double pd)
                    {
                        return 0.5 * ((-pa + pc) + 2 * (2 * pa - 5 * pb + 4 * pc - pd) * t + 3 * (-pa + 3 * pb - 3 * pc + pd) * t2);
                    };
                    const double x = pos (a.x, b.x, c.x, d.x), y = pos (a.y, b.y, c.y, d.y);
                    double dx = der (a.x, b.x, c.x, d.x), dy = der (a.y, b.y, c.y, d.y);
                    const double len = std::hypot (dx, dy);
                    if (len > 1e-9) { dx /= len; dy /= len; }
                    const double w = 0.5 * (b.w + (c.w - b.w) * (3 * t2 - 2 * t3));
                    left.push_back ({ x - dy * w, y + dx * w });
                    right.push_back ({ x + dy * w, y - dx * w });
                }
            }
            p.m (left[0].first, left[0].second);
            for (size_t i = 1; i < left.size(); ++i) p.l (left[i].first, left[i].second);
            for (size_t i = right.size(); i-- > 0;) p.l (right[i].first, right[i].second);
            p.close();
            p.fill();
        }

        // A broad pen (a nib of fixed angle and length, like calligraphy) moved along straight steps: thick across
        // the nib, thin along it, and the corners join cleanly.
        void nib (Pen& p, const std::vector<std::pair<double, double>>& pts, double angleDeg, double length)
        {
            const double nx = std::cos (angleDeg * kPi / 180.0) * length / 2, ny = std::sin (angleDeg * kPi / 180.0) * length / 2;
            for (size_t i = 0; i + 1 < pts.size(); ++i)
            {
                auto [x1, y1] = pts[i];
                auto [x2, y2] = pts[i + 1];
                double q[4][2] = { { x1 - nx, y1 - ny }, { x2 - nx, y2 - ny }, { x2 + nx, y2 + ny }, { x1 + nx, y1 + ny } };
                const double area = (q[1][0] - q[0][0]) * (q[3][1] - q[0][1]) - (q[3][0] - q[0][0]) * (q[1][1] - q[0][1]);
                if (area < 0) { std::swap (q[1][0], q[3][0]); std::swap (q[1][1], q[3][1]); }   // all the same way round
                p.m (q[0][0], q[0][1]);
                for (int k = 1; k < 4; ++k) p.l (q[k][0], q[k][1]);
                p.close();
            }
            p.fill();
        }

        // Points along a cubic Bezier (without its first point).
        void bezierPoints (std::vector<std::pair<double, double>>& pts, double x1, double y1, double x2, double y2,
                           double x3, double y3, int steps)
        {
            const auto [x0, y0] = pts.back();
            for (int i = 1; i <= steps; ++i)
            {
                const double t = i / (double) steps, u = 1.0 - t;
                pts.push_back ({ u * u * u * x0 + 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t * x3,
                                 u * u * u * y0 + 3 * u * u * t * y1 + 3 * u * t * t * y2 + t * t * t * y3 });
            }
        }
    }

    // -----------------------------------------------------------------------
    // Note heads
    // -----------------------------------------------------------------------
    void blackHead (std::string& out, double x, double y, double sp)
    {
        Pen p { out, x, y, sp };
        ellipse (p, kHeadWidth / 2, 0.0, 0.62, 0.47, 20.0);
        p.fill();
    }

    void halfHead (std::string& out, double x, double y, double sp)
    {
        Pen p { out, x, y, sp };
        ellipse (p, kHeadWidth / 2, 0.0, 0.62, 0.47, 20.0);
        ellipse (p, kHeadWidth / 2, 0.0, 0.47, 0.17, 34.0);
        p.fillEvenOdd();
    }

    void wholeHead (std::string& out, double x, double y, double sp)
    {
        Pen p { out, x, y, sp };
        ellipse (p, kWholeWidth / 2, 0.0, 0.85, 0.50, 0.0);
        ellipse (p, kWholeWidth / 2, 0.0, 0.40, 0.27, 55.0);
        p.fillEvenOdd();
    }

    void crossHead (std::string& out, double x, double y, double sp)
    {
        Pen p { out, x, y, sp };
        const double t = 0.09;   // half the line thickness (across)
        polygon (p, { { 0.10, -0.46 + t }, { 0.10 + t, -0.46 }, { kHeadWidth - 0.10, 0.46 - t }, { kHeadWidth - 0.10 - t, 0.46 } });
        polygon (p, { { 0.10, 0.46 - t }, { 0.10 + t, 0.46 }, { kHeadWidth - 0.10, -0.46 + t }, { kHeadWidth - 0.10 - t, -0.46 } });
        p.fill();
    }

    void diamondHead (std::string& out, double x, double y, double sp, bool filled)
    {
        Pen p { out, x, y, sp };
        const double w = kHeadWidth;
        polygon (p, { { 0.0, 0.0 }, { w / 2, 0.52 }, { w, 0.0 }, { w / 2, -0.52 } });
        if (filled) { p.fill(); return; }
        polygon (p, { { 0.22, 0.0 }, { w / 2, 0.32 }, { w - 0.22, 0.0 }, { w / 2, -0.32 } });
        p.fillEvenOdd();
    }

    // -----------------------------------------------------------------------
    // Accidentals
    // -----------------------------------------------------------------------
    double accidentalWidth (int a)
    {
        return a > 0 ? kSharpWidth : a < 0 ? kFlatWidth : kNaturalWidth;
    }

    void accidental (std::string& out, int a, double x, double y, double sp)
    {
        Pen p { out, x, y, sp };
        if (a > 0)
        {
            polygon (p, { { 0.26, -1.30 }, { 0.38, -1.30 }, { 0.38, 1.26 }, { 0.26, 1.26 } });
            polygon (p, { { 0.62, -1.26 }, { 0.74, -1.26 }, { 0.74, 1.30 }, { 0.62, 1.30 } });
            p.fill();
            slantedBar (p, 0.0, -0.58, kSharpWidth, -0.28, 0.36);
            slantedBar (p, 0.0, 0.30, kSharpWidth, 0.60, 0.36);
            p.fill();
        }
        else if (a < 0)
        {
            polygon (p, { { 0.04, -0.56 }, { 0.17, -0.56 }, { 0.17, 1.75 }, { 0.04, 1.75 } });
            p.fill();
            p.m (0.12, 0.22);
            p.c (0.42, 0.56, 0.92, 0.54, 0.90, 0.10);
            p.c (0.88, -0.24, 0.46, -0.44, 0.12, -0.56);
            p.close();
            p.m (0.17, 0.02);
            p.c (0.36, 0.26, 0.66, 0.30, 0.64, 0.06);
            p.c (0.62, -0.14, 0.40, -0.30, 0.17, -0.40);
            p.close();
            p.fillEvenOdd();
        }
        else
        {
            polygon (p, { { 0.06, -0.50 }, { 0.18, -0.50 }, { 0.18, 1.36 }, { 0.06, 1.36 } });
            polygon (p, { { 0.52, -1.36 }, { 0.64, -1.36 }, { 0.64, 0.50 }, { 0.52, 0.50 } });
            p.fill();
            slantedBar (p, 0.06, 0.26, 0.64, 0.44, 0.32);
            slantedBar (p, 0.06, -0.44, 0.64, -0.26, 0.32);
            p.fill();
        }
    }

    // -----------------------------------------------------------------------
    // Rests
    // -----------------------------------------------------------------------
    double restWidth (int value)
    {
        switch (value)
        {
            case 1: case 2: return 1.15;
            case 4: return 1.05;
            case 8: return 1.0;
            case 16: return 1.25;
            case 32: return 1.45;
            default: return 1.65;
        }
    }

    void rest (std::string& out, int value, double x, double y, double sp)
    {
        Pen p { out, x, y, sp };
        if (value == 1) { polygon (p, { { 0, 0.5 }, { 1.15, 0.5 }, { 1.15, 1.0 }, { 0, 1.0 } }); p.fill(); return; }
        if (value == 2) { polygon (p, { { 0, 0.0 }, { 1.15, 0.0 }, { 1.15, 0.5 }, { 0, 0.5 } }); p.fill(); return; }
        if (value == 4)
        {
            std::vector<std::pair<double, double>> pts { { 0.34, 1.42 }, { 0.78, 0.78 }, { 0.36, 0.18 }, { 0.80, -0.50 } };
            bezierPoints (pts, 0.40, -0.52, 0.18, -0.78, 0.30, -1.08, 6);
            bezierPoints (pts, 0.36, -1.24, 0.50, -1.36, 0.64, -1.44, 4);
            nib (p, pts, -38.0, 0.52);
            return;
        }
        // 8th, 16th, 32nd, 64th: a slanting stem with one blob and arm per flag.
        const int count = value == 8 ? 1 : value == 16 ? 2 : value == 32 ? 3 : 4;
        const double top = value >= 32 ? 1.58 : 0.58, bottom = value == 8 ? -1.0 : value == 64 ? -3.0 : -2.0;
        const double slope = 0.30;   // across per staff space down
        auto stemX = [&] (double v) { return 1.0 - slope * (top - v) + (value == 8 ? 0.0 : 0.15); };
        ribbon (p, { { stemX (top), top, 0.13 }, { stemX (bottom), bottom, 0.13 } }, 2);
        for (int i = 0; i < count; ++i)
        {
            const double armY = top - i * 1.0;
            const double sx = stemX (armY);
            ellipse (p, sx - 0.68, armY - 0.18, 0.25, 0.25, 0.0);
            p.fill();
            ribbon (p, { { sx - 0.66, armY - 0.38, 0.06 }, { sx - 0.30, armY - 0.32, 0.10 }, { sx, armY, 0.13 } }, 6);
        }
    }

    // -----------------------------------------------------------------------
    // Flags
    // -----------------------------------------------------------------------
    void flags (std::string& out, int count, bool up, double x, double y, double sp)
    {
        const double d = up ? 1.0 : -1.0;
        for (int i = 0; i < count; ++i)
        {
            Pen p { out, x, y - d * i * 0.85 * sp, sp };
            const double len = count == 1 ? 1.0 : 0.82;
            p.m (0.0, 0.0);
            p.c (0.10, -d * 0.60 * len, 1.05, -d * 1.0 * len, 1.08, -d * 1.95 * len);
            p.c (1.10, -d * 2.45 * len, 0.92, -d * 2.85 * len, 0.72, -d * 3.15 * len);
            p.c (0.90, -d * 2.75 * len, 0.94, -d * 2.35 * len, 0.90, -d * 2.05 * len);
            p.c (0.82, -d * 1.45 * len, 0.40, -d * 1.15 * len, 0.0, -d * 1.05 * len);
            p.close();
            p.fill();
        }
    }

    // -----------------------------------------------------------------------
    // Treble clef
    // -----------------------------------------------------------------------
    void trebleClef (std::string& out, double x, double y, double sp)
    {
        Pen p { out, x, y, sp };
        // The bowl: from inside the curl round the G line, out and up across the stem to the top loop.
        const double cx = 1.40, cy = 0.0;
        std::vector<Key> bowl;
        auto polar = [&] (double deg, double r, double w) { bowl.push_back ({ cx + r * std::cos (deg * kPi / 180), cy + r * std::sin (deg * kPi / 180), w }); };
        polar (-20, 0.36, 0.16);
        polar (50, 0.46, 0.14);
        polar (135, 0.62, 0.24);
        polar (190, 0.98, 0.38);
        polar (250, 1.14, 0.28);
        polar (290, 1.16, 0.16);
        polar (350, 1.22, 0.32);
        polar (40, 1.26, 0.26);
        bowl.push_back ({ 1.75, 1.42, 0.30 });
        bowl.push_back ({ 1.12, 2.08, 0.34 });
        bowl.push_back ({ 0.80, 2.92, 0.28 });
        bowl.push_back ({ 0.98, 3.82, 0.18 });
        bowl.push_back ({ 1.50, 4.40, 0.12 });
        bowl.push_back ({ 1.84, 4.02, 0.13 });
        ribbon (p, bowl, 10);
        // The stem, down to the hook at the bottom.
        ribbon (p, { { 1.84, 4.02, 0.13 }, { 1.72, 3.0, 0.15 }, { 1.58, 0.5, 0.16 }, { 1.46, -1.5, 0.16 },
                     { 1.30, -2.30, 0.14 }, { 0.95, -2.62, 0.12 }, { 0.55, -2.45, 0.10 } }, 10);
        ellipse (p, 0.72, -2.12, 0.38, 0.38, 0.0);
        p.fill();
    }

    // -----------------------------------------------------------------------
    // Curves, arrows, dots
    // -----------------------------------------------------------------------
    void curve (std::string& out, double x1, double y1, double x2, double y2, double bulge, double thickness)
    {
        const double dx = x2 - x1, dy = y2 - y1, len = std::hypot (dx, dy);
        if (len < 1e-6) return;
        const double nx = -dy / len, ny = dx / len;   // left of the direction (up when going right)
        const double outer = bulge * 4.0 / 3.0;
        const double inner = (bulge - (bulge >= 0 ? thickness : -thickness)) * 4.0 / 3.0;
        Pen p { out, 0.0, 0.0, 1.0 };
        p.m (x1, y1);
        p.c (x1 + dx * 0.25 + nx * outer, y1 + dy * 0.25 + ny * outer, x1 + dx * 0.75 + nx * outer, y1 + dy * 0.75 + ny * outer, x2, y2);
        p.c (x1 + dx * 0.75 + nx * inner, y1 + dy * 0.75 + ny * inner, x1 + dx * 0.25 + nx * inner, y1 + dy * 0.25 + ny * inner, x1, y1);
        p.close();
        p.fill();
    }

    void arrowHead (std::string& out, double x, double y, double dx, double dy, double size)
    {
        const double len = std::hypot (dx, dy);
        if (len < 1e-9) return;
        dx /= len;
        dy /= len;
        Pen p { out, 0.0, 0.0, 1.0 };
        polygon (p, { { x, y }, { x - dx * size - dy * size * 0.42, y - dy * size + dx * size * 0.42 },
                      { x - dx * size + dy * size * 0.42, y - dy * size - dx * size * 0.42 } });
        p.fill();
    }

    void dot (std::string& out, double x, double y, double radius)
    {
        Pen p { out, 0.0, 0.0, 1.0 };
        ellipse (p, x, y, radius, radius, 0.0);
        p.fill();
    }
}
