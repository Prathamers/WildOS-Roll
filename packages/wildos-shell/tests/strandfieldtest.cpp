#include "strandfield.h"

#include <QTest>

#include <cmath>

// Drift's strands: that they stay on the screen, fade right away, and
// neither grow in number nor depend on how often they are moved.
class StrandFieldTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void startsUnderWay();
    void trailsFadeToNothing();
    void doesNotGrow();
    void sameAtAnyFrameRate_data();
    void sameAtAnyFrameRate();
    void followsSizeAndNumber();

private:
    static int points(const StrandField &field)
    {
        int count = 0;
        for (const StrandField::Trail &trail : field.trails()) {
            count += trail.count;
        }
        return count;
    }
    // Their whole length, which a trail cut short by running out of points
    // would change.
    static double drawn(const StrandField &field)
    {
        double length = 0;
        for (const StrandField::Trail &trail : field.trails()) {
            for (int i = 1; i < trail.count; ++i) {
                const auto &a = trail.point(i - 1), &b = trail.point(i);
                length += std::hypot(b.x - a.x, b.y - a.y);
            }
        }
        return length;
    }
};

void StrandFieldTest::startsUnderWay()
{
    StrandField field(1);
    field.reset(1400, 787, 1600);
    QCOMPARE(field.strands(), 1600);
    // Trails behind them, not dots.
    QVERIFY(drawn(field) > 1600 * 50);
}

void StrandFieldTest::trailsFadeToNothing()
{
    QCOMPARE(StrandField::strength(0), 1.f);
    QCOMPARE(StrandField::strength(StrandField::lasts), 0.f);
    QVERIFY(StrandField::strength(StrandField::lasts - 0.05) < 0.5f / 255);
    // The design's 4.5% a frame.
    QVERIFY(std::abs(StrandField::strength(1 / 60.) - 0.955f) < 0.002f);

    StrandField field(1);
    field.reset(1400, 787, 1600);
    for (int i = 0; i < 100; ++i) {
        field.step(1 / 30.);
    }
    for (const StrandField::Trail &trail : field.trails()) {
        QVERIFY(trail.count == 0 || field.now() - trail.point(0).at < StrandField::lasts);
    }
}

void StrandFieldTest::doesNotGrow()
{
    StrandField field(1);
    field.reset(1400, 787, 400);
    for (int i = 0; i < 30 * 60; ++i) {
        field.step(1 / 30.);
    }
    const size_t kept = field.trails().size();
    for (int i = 0; i < 30 * 600; ++i) {
        field.step(1 / 30.);
    }
    QVERIFY(field.trails().size() <= kept + kept / 5);
    QCOMPARE(field.strands(), 400);
}

void StrandFieldTest::sameAtAnyFrameRate_data()
{
    QTest::addColumn<double>("rate");
    for (const double rate : {10., 15., 20., 24., 60., 144.}) {
        QTest::newRow(qPrintable(QString::number(rate))) << rate;
    }
}

void StrandFieldTest::sameAtAnyFrameRate()
{
    QFETCH(double, rate);
    const auto run = [](double rate) {
        StrandField field(1);
        field.reset(1400, 787, 1600);
        double length = 0;
        for (int second = 0; second < 5; ++second) {
            for (int i = 0; i < int(rate); ++i) {
                field.step(1 / rate);
            }
            length += drawn(field);
        }
        return length;
    };
    const double usual = run(30);
    QVERIFY2(std::abs(run(rate) - usual) < usual * 0.05, qPrintable(QString::number(run(rate) / usual)));
}

void StrandFieldTest::followsSizeAndNumber()
{
    StrandField field(1);
    field.reset(1400, 787, 1600);
    field.resize(1400, 400, 300);
    QCOMPARE(field.strands(), 300);
    for (int i = 0; i < 90; ++i) {
        field.step(1 / 30.);
    }
    int outside = 0;
    for (const StrandField::Trail &trail : field.trails()) {
        for (int i = 0; i < trail.count; ++i) {
            // A strand is only found to have left once it has.
            outside += trail.point(i).y > 404;
        }
    }
    QCOMPARE(outside, 0);
    QVERIFY(points(field) < 300 * 2.5 * StrandField::Trail::capacity);
    field.resize(1400, 400, 900);
    QCOMPARE(field.strands(), 900);
}

QTEST_GUILESS_MAIN(StrandFieldTest)
#include "strandfieldtest.moc"
