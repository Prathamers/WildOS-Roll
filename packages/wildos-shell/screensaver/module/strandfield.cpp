#include "strandfield.h"

#include <algorithm>
#include <cmath>

namespace
{
constexpr double pace = 70;
// The design fades the picture by 4.5% sixty times a second.
const double fading = -60 * std::log(1 - 0.045);
// A bend shows as a bend with points this often. A step is never longer, so
// a trail has at most lasts / spacing points and the one being drawn.
constexpr double spacing = 0.05;
}

float StrandField::strength(double age)
{
    static const double end = std::exp(-fading * lasts);
    return age >= lasts ? 0.f : float((std::exp(-fading * age) - end) / (1 - end));
}

StrandField::StrandField(quint32 seed)
    : m_random(seed)
{
}

double StrandField::random(double from, double to)
{
    return from + m_random.generateDouble() * (to - from);
}

double StrandField::heading(double x, double y) const
{
    return std::sin(x * 0.0031 + m_now * 0.07) * 2.1 + std::sin(y * 0.0042 - m_now * 0.05) * 1.9 + std::sin((x + y) * 0.0019 + m_now * 0.03) * 1.6;
}

void StrandField::add(Trail &trail, const Strand &strand, double heading)
{
    if (trail.count == Trail::capacity) {
        trail.first = (trail.first + 1) % Trail::capacity;
        --trail.count;
    }
    trail.points[(trail.first + trail.count) % Trail::capacity] = {float(strand.x), float(strand.y), float(std::cos(heading)), float(std::sin(heading)), m_now};
    ++trail.count;
}

StrandField::Strand StrandField::born(double life)
{
    Strand strand{random(0, m_width), random(0, m_height), life, 0};
    if (m_free.empty()) {
        strand.trail = int(m_trails.size());
        m_trails.emplace_back();
    } else {
        strand.trail = m_free.back();
        m_free.pop_back();
    }
    Trail &trail = m_trails[strand.trail];
    trail.first = 0;
    trail.count = 0;
    // Where it starts, and its moving end.
    const double angle = heading(strand.x, strand.y);
    add(trail, strand, angle);
    add(trail, strand, angle);
    return strand;
}

void StrandField::reset(double width, double height, int count)
{
    m_strands.clear();
    m_trails.clear();
    m_free.clear();
    resize(width, height, count);
    for (double warm = 0; warm < 3; warm += spacing) {
        advance(spacing);
    }
}

void StrandField::resize(double width, double height, int count)
{
    m_width = width;
    m_height = height;
    if (count < strands()) {
        m_strands.resize(count);
    }
    m_strands.reserve(count);
    while (strands() < count) {
        m_strands.push_back(born(random(0, 200.0 / 60)));
    }
}

void StrandField::step(double seconds)
{
    while (seconds > 0) {
        advance(std::min(seconds, spacing));
        seconds -= spacing;
    }
}

void StrandField::advance(double seconds)
{
    m_now += seconds;
    for (Strand &strand : m_strands) {
        const double angle = heading(strand.x, strand.y);
        strand.x += std::cos(angle) * pace * seconds;
        strand.y += std::sin(angle) * pace * seconds;
        strand.life -= seconds;

        // The last point is the strand's end and moves with it. Once it is
        // far enough from the one before, it stays and a new one goes on.
        Trail &trail = m_trails[strand.trail];
        if (trail.count > 1 && trail.point(trail.count - 1).at - trail.point(trail.count - 2).at < spacing * 0.99) {
            --trail.count;
        }
        add(trail, strand, angle);

        if (strand.life < 0 || strand.x < 0 || strand.y < 0 || strand.x > m_width || strand.y > m_height) {
            // What it drew stays behind and fades.
            strand = born(random(80.0 / 60, 260.0 / 60));
        }
    }

    for (int i = 0; i < int(m_trails.size()); ++i) {
        Trail &trail = m_trails[i];
        if (trail.count == 0) {
            continue;
        }
        while (trail.count > 0 && m_now - trail.point(0).at >= lasts) {
            trail.first = (trail.first + 1) % Trail::capacity;
            --trail.count;
        }
        // A living strand has just added its end, so this one has none.
        if (trail.count == 0) {
            m_free.push_back(i);
        }
    }
}
