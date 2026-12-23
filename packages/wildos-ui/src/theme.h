#pragma once

#include <KConfigWatcher>
#include <QColor>
#include <QObject>
#include <QQmlEngine>
#include <QTimer>

// What the system decides for every Wild OS surface: the accent chosen in
// Settings > Personalisation, whether the session is dark or light, and the
// theme's glass tint. The first two live in kdeglobals ([General]
// AccentColor and ColorScheme), the theme in wildosrc ([Theme] Id, one of
// /usr/share/wildos/themes/<id>.json). Settings writes all of them with
// KConfig::Notify, so apps, plasmoids and the shell repaint the moment any
// changes.
class Theme : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QColor accent READ accent NOTIFY accentChanged)
    Q_PROPERTY(bool dark READ dark NOTIFY darkChanged)
    // An app's own choice over the session's: "light", "dark" or "" to
    // follow Wild OS. It lasts for this process only (Mail's Theme setting).
    Q_PROPERTY(QString appScheme READ appScheme WRITE setAppScheme NOTIFY darkChanged)
    Q_PROPERTY(QString colourScheme READ colourScheme NOTIFY darkChanged)
    // Settings > Accessibility > High contrast, which applies the
    // WildOSHighContrast scheme; Style then draws solid black surfaces,
    // white text and strong edges instead of glass.
    Q_PROPERTY(bool highContrast READ highContrast NOTIFY darkChanged)
    // Qt.application.font is a constant snapshot in QML, so a text size
    // change from Settings would only show after a restart; this follows
    // the application's font change events instead.
    Q_PROPERTY(qreal fontPointSize READ fontPointSize NOTIFY fontPointSizeChanged)
    // The family of the system font (kdeglobals [General] font), chosen in
    // Settings > Personalisation > Fonts; Albert Sans unless changed. Read
    // from kdeglobals rather than the application font, so a process
    // without KDE's platform theme (the sign-in screen, a preview) still
    // draws Albert Sans and not fontconfig's default.
    Q_PROPERTY(QString fontFamily READ fontFamily NOTIFY fontFamilyChanged)
    // Settings > Accessibility > Reduce motion, which sets KDE's animation
    // speed to instant (kdeglobals [KDE] AnimationDurationFactor=0).
    Q_PROPERTY(bool reducedMotion READ reducedMotion NOTIFY reducedMotionChanged)
    // KDE's animation speed (AnimationDurationFactor), which paces KWin's
    // window effects; the apps' own Style durations keep Fluent's timings
    // and only follow it to 0, reduced motion.
    Q_PROPERTY(qreal animationFactor READ animationFactor NOTIFY reducedMotionChanged)
    // Settings > Accessibility > Stronger text on glass (wildosrc
    // [Accessibility] StrongerText): Style makes glass nearly solid and
    // muted text brighter.
    Q_PROPERTY(bool strongerText READ strongerText NOTIFY strongerTextChanged)

    // The theme picked in Settings > Personalisation > Themes ("dawn" when
    // none has been).
    Q_PROPERTY(QString themeId READ themeId NOTIFY themeChanged)
    // Every glass surface is tinted relative to glassReference, the colour
    // of the reference surface (window glass in dark mode, the theme cards'
    // light glass in light mode). glassTint is the theme's glass while the
    // session is in the theme's own mode, otherwise the reference, so a
    // light theme switched to dark by hand falls back to the stock glass.
    Q_PROPERTY(QColor glassReference READ glassReference NOTIFY themeChanged)
    Q_PROPERTY(QColor glassTint READ glassTint NOTIFY themeChanged)
    // A taskbar glass of its own (Overclock's is darker than its windows).
    Q_PROPERTY(bool hasTaskbarTint READ hasTaskbarTint NOTIFY themeChanged)
    Q_PROPERTY(QColor taskbarTint READ taskbarTint NOTIFY themeChanged)
    // Settings > Personalisation > Taskbar > Transparency (wildosrc
    // [Taskbar] Transparency): 0 is solid, 100 the clearest, and 25 the
    // glass as the theme gives it. With Transparency effects off Style
    // makes the bar solid with everything else.
    Q_PROPERTY(int taskbarTransparency READ taskbarTransparency NOTIFY taskbarTransparencyChanged)
    // Settings > Personalisation > Transparency effects, which is KWin's blur
    // (kwinrc [Plugins] blurEnabled). Until someone chooses, KWin leaves it
    // off where the processor draws the desktop, and this says so. Style
    // makes every glass surface solid while it is false: with nothing
    // blurred behind them, what is there showed through as it is.
    Q_PROPERTY(bool transparency READ transparency NOTIFY transparencyChanged)
    // A glass of its own for Start, the flyouts and menus. Mica's tints are
    // near neutral, so one tint cannot scale Dawn's blue panel glass to a
    // theme's window glass and its panel glass at once.
    Q_PROPERTY(bool hasPanelTint READ hasPanelTint NOTIFY themeChanged)
    Q_PROPERTY(QColor panelTint READ panelTint NOTIFY themeChanged)
    // The theme's text colours hold only for the theme's own accent in its
    // own mode; any other accent gets the computed ones.
    Q_PROPERTY(bool themeAccent READ themeAccent NOTIFY themeChanged)
    Q_PROPERTY(QColor textOnAccent READ textOnAccent NOTIFY themeChanged)
    Q_PROPERTY(QColor accentText READ accentText NOTIFY themeChanged)

public:
    explicit Theme(QObject *parent = nullptr);

    QColor accent() const { return m_accent; }
    bool dark() const { return m_dark; }
    QString appScheme() const { return m_appScheme; }
    void setAppScheme(const QString &scheme);
    QString colourScheme() const { return m_scheme; }
    bool highContrast() const { return m_scheme == QLatin1String("WildOSHighContrast"); }
    qreal fontPointSize() const;
    QString fontFamily() const { return m_fontFamily; }
    bool reducedMotion() const { return m_reducedMotion; }
    qreal animationFactor() const { return m_animationFactor; }
    bool strongerText() const { return m_strongerText; }

    QString themeId() const { return m_themeId; }
    QColor glassReference() const;
    QColor glassTint() const;
    bool hasTaskbarTint() const { return themeMode() && m_taskbarTint.isValid(); }
    QColor taskbarTint() const { return m_taskbarTint; }
    int taskbarTransparency() const { return m_taskbarTransparency; }
    bool transparency() const { return m_transparency; }
    bool hasPanelTint() const { return themeMode() && m_panelTint.isValid(); }
    QColor panelTint() const { return m_panelTint; }
    bool themeAccent() const;
    QColor textOnAccent() const { return m_textOnAccent; }
    QColor accentText() const { return m_accentText; }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

Q_SIGNALS:
    void accentChanged();
    void darkChanged();
    void fontPointSizeChanged();
    void fontFamilyChanged();
    void reducedMotionChanged();
    void strongerTextChanged();
    void themeChanged();
    void taskbarTransparencyChanged();
    void transparencyChanged();

private:
    void read();
    void readTheme();
    void readAccessibility();
    void readTaskbar();
    void readEffects();
    // The session is in the mode the theme was made for.
    bool themeMode() const;

    KConfigWatcher::Ptr m_watcher;
    KConfigWatcher::Ptr m_wildosWatcher;
    KConfigWatcher::Ptr m_effectsWatcher;
    QTimer m_settle;
    QColor m_accent;
    bool m_dark = true;
    QString m_appScheme;
    bool m_reducedMotion = false;
    qreal m_animationFactor = 1.0;
    bool m_strongerText = false;
    QString m_scheme;
    QString m_fontFamily;

    QString m_themeId;
    QString m_themeMode;
    QColor m_themeAccent;
    QColor m_glass;
    QColor m_taskbarTint;
    int m_taskbarTransparency = 25;
    bool m_transparency = true;
    QColor m_panelTint;
    QColor m_textOnAccent;
    QColor m_accentText;
};
