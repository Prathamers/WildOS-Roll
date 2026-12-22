#pragma once

#include <QRandomGenerator>

#include <array>
#include <vector>

// Drift's strands: points carried along by a slowly changing current, each
// remembering the way it came for as long as its trail can be seen. No
// pictures and no scene graph in here, so the tests can run it.
//
// Lengths are in units, 1400 to the longer side of the screen, and times in
// seconds. Nothing depends on how often step() is called.
class StrandField
{
public:
    struct Point {
        float x;
        float y;
        // Which way it was heading, as an angle's cosine and sine.
        float cos;
        float sin;
        double at;
    };

    // A strand's way so far, or what is left of one that has ended: a ring,
    // the oldest point at first.
    struct Trail {
        static constexpr int capacity = 48;
        std::array<Point, capacity> points;
        int first = 0;
        int count = 0;

        const Point &point(int i) const { return points[(first + i) % capacity]; }
    };

    // A trail has gone from sight after this long.
    static constexpr double lasts = 2.0;

    // How much of a trail is left to see, from 1 to 0 at the end.
    static float strength(double age);

    explicit StrandField(quint32 seed);

    // Starts again with this many strands on a field this large, with their
    // trails already behind them.
    void reset(double width, double height, int count);
    // Changes the size or number, leaving the strands that still fit.
    void resize(double width, double height, int count);
    void step(double seconds);

    double now() const { return m_now; }
    int strands() const { return int(m_strands.size()); }
    const std::vector<Trail> &trails() const { return m_trails; }

private:
    struct Strand {
        double x;
        double y;
        double life;
        int trail;
    };

    double random(double from, double to);
    double heading(double x, double y) const;
    Strand born(double life);
    void add(Trail &trail, const Strand &strand, double heading);
    void advance(double seconds);

    QRandomGenerator m_random;
    double m_width = 0;
    double m_height = 0;
    double m_now = 0;
    std::vector<Strand> m_strands;
    std::vector<Trail> m_trails;
    // Trails nobody uses, for the next strand that starts.
    std::vector<int> m_free;
};
