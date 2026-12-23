#pragma once

#include <QCache>
#include <QColor>
#include <QFont>
#include <QHash>
#include <QImage>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QStack>
#include <QStaticText>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <litehtml/litehtml.h>

#include <memory>

#include "messageview.h"
class QNetworkAccessManager;

// Draws an email's HTML with litehtml: HTML and CSS only, no scripts, no
// plug-ins, nothing fetched unless the person says "Show pictures". It is a
// viewport onto the rendered message: QML scrolls it by setting contentY,
// so a long newsletter never needs one huge texture.
class HtmlView : public QQuickPaintedItem, private litehtml::document_container
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QString html READ html WRITE setHtml NOTIFY htmlChanged)
    Q_PROPERTY(MessageView *message READ message WRITE setMessage NOTIFY messageChanged)
    Q_PROPERTY(bool allowRemote READ allowRemote WRITE setAllowRemote NOTIFY allowRemoteChanged)
    Q_PROPERTY(bool paper READ paper WRITE setPaper NOTIFY paperChanged)
    // Designed mail turned dark, as Outlook's dark mode does: light
    // backgrounds darkened and dark ink lightened, hue kept, text held to
    // 4.5:1, pictures as they are.
    Q_PROPERTY(bool darken READ darken WRITE setDarken NOTIFY paperChanged)
    // The pane under the dark sheet, which white in the message becomes.
    Q_PROPERTY(QColor surfaceColor READ surfaceColor WRITE setSurfaceColor NOTIFY coloursChanged)
    Q_PROPERTY(QColor textColor READ textColor WRITE setTextColor NOTIFY coloursChanged)
    Q_PROPERTY(QColor linkColor READ linkColor WRITE setLinkColor NOTIFY coloursChanged)
    Q_PROPERTY(QColor quoteColor READ quoteColor WRITE setQuoteColor NOTIFY coloursChanged)
    Q_PROPERTY(qreal fontSize READ fontSize WRITE setFontSize NOTIFY coloursChanged)
    Q_PROPERTY(qreal contentY READ contentY WRITE setContentY NOTIFY contentYChanged)
    Q_PROPERTY(int contentHeight READ contentHeight NOTIFY contentHeightChanged)
    Q_PROPERTY(int contentWidth READ contentWidth NOTIFY contentHeightChanged)
    Q_PROPERTY(QString hoveredLink READ hoveredLink NOTIFY hoveredLinkChanged)
    // The words the message shows for that link.
    Q_PROPERTY(QString hoveredLinkText READ hoveredLinkText NOTIFY hoveredLinkChanged)
    // Words to find in the message (the pane's Find bar): how many there
    // are, and which one is picked out from the rest, -1 for none.
    Q_PROPERTY(QString findText READ findText WRITE setFindText NOTIFY findTextChanged)
    Q_PROPERTY(int findCount READ findCount NOTIFY findCountChanged)
    Q_PROPERTY(int findCurrent READ findCurrent WRITE setFindCurrent NOTIFY findCurrentChanged)
    Q_PROPERTY(QColor findColor MEMBER m_findColor NOTIFY findCurrentChanged)
    Q_PROPERTY(QColor findCurrentColor MEMBER m_findCurrentColor NOTIFY findCurrentChanged)
    Q_PROPERTY(QColor findCurrentInk MEMBER m_findCurrentInk NOTIFY findCurrentChanged)
    // Text chosen with the mouse (drag, double-click for a word, three
    // clicks for a line) or Ctrl+A, for Ctrl+C and the menu's Copy.
    Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectionChanged)
    // While a selection is dragged past the top or bottom: how far to
    // scroll each frame (up is negative), so the pane can follow it.
    Q_PROPERTY(qreal dragScroll READ dragScroll NOTIFY dragScrollChanged)
    Q_PROPERTY(QColor selectionColor READ selectionColor WRITE setSelectionColor NOTIFY coloursChanged)

public:
    explicit HtmlView(QQuickItem *parent = nullptr);
    ~HtmlView() override;

    QString html() const
    {
        return m_html;
    }
    void setHtml(const QString &html);
    MessageView *message() const
    {
        return m_message;
    }
    void setMessage(MessageView *message);
    bool allowRemote() const
    {
        return m_allowRemote;
    }
    void setAllowRemote(bool allow);
    bool paper() const
    {
        return m_paper;
    }
    void setPaper(bool paper);
    bool darken() const
    {
        return m_darken;
    }
    void setDarken(bool darken);
    QColor surfaceColor() const
    {
        return m_surface;
    }
    void setSurfaceColor(const QColor &c);
    QColor textColor() const
    {
        return m_textColor;
    }
    void setTextColor(const QColor &c);
    QColor linkColor() const
    {
        return m_linkColor;
    }
    void setLinkColor(const QColor &c);
    QColor quoteColor() const
    {
        return m_quoteColor;
    }
    void setQuoteColor(const QColor &c);
    qreal fontSize() const
    {
        return m_fontSize;
    }
    void setFontSize(qreal size);
    qreal contentY() const
    {
        return m_contentY;
    }
    void setContentY(qreal y);
    int contentHeight() const
    {
        return m_contentHeight;
    }
    int contentWidth() const
    {
        return m_contentWidth;
    }
    QString hoveredLink() const
    {
        return m_hoveredLink;
    }
    QString hoveredLinkText() const
    {
        return m_hoveredLinkText;
    }
    QString findText() const
    {
        return m_findText;
    }
    void setFindText(const QString &text);
    int findCount() const
    {
        return int(m_finds.size());
    }
    int findCurrent() const
    {
        return m_findCurrent;
    }
    void setFindCurrent(int index);
    // Where a found place is in the whole message, for scrolling to it.
    Q_INVOKABLE QRectF findRect(int index);
    bool hasSelection() const
    {
        return m_anchor != m_focus;
    }
    QColor selectionColor() const
    {
        return m_selectionColor;
    }
    void setSelectionColor(const QColor &c);

    // The pictures from the web that have arrived, by address.
    QHash<QString, QImage> pictures() const
    {
        return m_images;
    }

    Q_INVOKABLE QString selectedText();
    Q_INVOKABLE void copy();
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clearSelection();

    void paint(QPainter *painter) override;

    // Asks which printer, then prints the message on white paper in dark
    // ink whatever the window's colours: who it is from and to, when it was
    // sent and its subject, then the message. False only when the printer
    // couldn't be started; closing the dialog is not a failure.
    Q_INVOKABLE bool print();

Q_SIGNALS:
    void htmlChanged();
    void messageChanged();
    void allowRemoteChanged();
    void paperChanged();
    void coloursChanged();
    void contentYChanged();
    void contentHeightChanged();
    void hoveredLinkChanged();
    void selectionChanged();
    void dragScrollChanged();
    void findTextChanged();
    void findCountChanged();
    void findCurrentChanged();
    // text is what the message shows for the link.
    void linkActivated(const QString &url, const QString &text);
    // A right click, with the link under the pointer if there is one.
    void contextRequested(const QString &link, qreal x, qreal y);

protected:
    void updatePolish() override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void mouseUngrabEvent() override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    // litehtml::document_container
    litehtml::uint_ptr create_font(const litehtml::tchar_t *faceName, int size, int weight, litehtml::font_style italic, unsigned int decoration,
                                   litehtml::font_metrics *fm) override;
    void delete_font(litehtml::uint_ptr hFont) override;
    int text_width(const litehtml::tchar_t *text, litehtml::uint_ptr hFont) override;
    void draw_text(litehtml::uint_ptr hdc, const litehtml::tchar_t *text, litehtml::uint_ptr hFont, litehtml::web_color color, const litehtml::position &pos) override;
    int pt_to_px(int pt) const override;
    int get_default_font_size() const override;
    const litehtml::tchar_t *get_default_font_name() const override;
    void draw_list_marker(litehtml::uint_ptr hdc, const litehtml::list_marker &marker) override;
    void load_image(const litehtml::tchar_t *src, const litehtml::tchar_t *baseurl, bool redraw_on_ready) override;
    void get_image_size(const litehtml::tchar_t *src, const litehtml::tchar_t *baseurl, litehtml::size &sz) override;
    void draw_background(litehtml::uint_ptr hdc, const litehtml::background_paint &bg) override;
    void draw_borders(litehtml::uint_ptr hdc, const litehtml::borders &borders, const litehtml::position &draw_pos, bool root) override;
    void set_caption(const litehtml::tchar_t *caption) override;
    void set_base_url(const litehtml::tchar_t *base_url) override;
    void link(const std::shared_ptr<litehtml::document> &doc, const litehtml::element::ptr &el) override;
    void on_anchor_click(const litehtml::tchar_t *url, const litehtml::element::ptr &el) override;
    void set_cursor(const litehtml::tchar_t *cursor) override;
    void transform_text(litehtml::tstring &text, litehtml::text_transform tt) override;
    void import_css(litehtml::tstring &text, const litehtml::tstring &url, litehtml::tstring &baseurl) override;
    void set_clip(const litehtml::position &pos, const litehtml::border_radiuses &bdr_radius, bool valid_x, bool valid_y) override;
    void del_clip() override;
    void get_client_rect(litehtml::position &client) const override;
    std::shared_ptr<litehtml::element> create_element(const litehtml::tchar_t *tag_name, const litehtml::string_map &attributes,
                                                      const std::shared_ptr<litehtml::document> &doc) override;
    void get_media_features(litehtml::media_features &media) const override;
    void get_language(litehtml::tstring &language, litehtml::tstring &culture) const override;

    void rebuild();
    // Rebuilds before the next frame, once for any number of changes.
    void scheduleRebuild();
    void relayout();
    void placeArrivedImages();
    QColor behindAt(const QPointF &at) const;
    QColor darkBack(const QColor &c);
    QColor darkLine(const QColor &c);
    QColor darkInk(const QColor &c, const QPointF &at);
    bool needsPlate(const QString &url, const QImage &image);
    QColor readable(const QColor &text, const QPointF &at);
    QImage scaledImage(const QString &url, const QImage &image, const QSize &device);
    void drawSlice(QPainter *painter, int top, int bottom);
    int drawHeading(QPainter *painter, int width, const QString &subject, const QStringList &lines) const;
    QString resolve(const QString &src) const;
    void fetch(const QString &url);
    QFont fontFor(litehtml::uint_ptr handle) const;

    // A place in the text: which run, and how many characters into it.
    struct Caret {
        int run = 0;
        int offset = 0;
        bool operator==(const Caret &o) const
        {
            return run == o.run && offset == o.offset;
        }
        bool operator<(const Caret &o) const
        {
            return run < o.run || (run == o.run && offset < o.offset);
        }
    };
    // A word (or space) litehtml drew, where it is in the whole message.
    struct Run {
        QString text;
        QRectF rect;
        QFont font;
    };
    void collectRuns();
    Caret caretAt(QPointF docPoint);
    qreal xOf(const Run &run, int offset) const;
    void setSelection(const Caret &anchor, const Caret &focus);
    void drawSelection(QPainter *painter);

    // A word as the message has it, in reading order, and where it is.
    // Runs come in the order they are painted, without the spaces, which
    // can't tell a wrapped line from a word that is bold in the middle.
    struct Word {
        QString text;
        QRectF rect;
        QFont font;
    };
    // The words as one line of plain small letters to search, and for each
    // letter of it the word it came from (-1 for a space) and its place.
    struct Letter {
        int word;
        int offset;
    };
    struct Find {
        int from;
        int to;
        // The word parts it covers, worked out when it is first drawn.
        QList<QPair<int, QRectF>> parts;
    };
    void collectWords(const litehtml::element::ptr &el, const QRectF &clip, QString &line);
    void updateFind();
    const QList<QPair<int, QRectF>> &partsOf(Find &find);
    void drawFinds(QPainter *painter);
    QList<Word> m_words;
    QList<Letter> m_letters;
    QList<Find> m_finds;
    QString m_findText;
    int m_findCurrent = -1;
    QColor m_findColor = QColor(255, 200, 60, 90);
    QColor m_findCurrentColor = QColor(255, 200, 60);
    QColor m_findCurrentInk = QColor(Qt::black);

    QString m_html;
    QPointer<MessageView> m_message;
    bool m_allowRemote = false;
    bool m_paper = false;
    bool m_darken = false;
    QColor m_surface = QColor(33, 35, 42);
    bool m_rebuildPending = false;
    QColor m_textColor = QColor(238, 241, 248);
    QColor m_linkColor = QColor(143, 180, 255);
    QColor m_quoteColor = QColor(238, 241, 248, 158);
    qreal m_fontSize = 14.5;
    qreal m_contentY = 0;
    int m_contentHeight = 0;
    int m_contentWidth = 0;
    int m_renderedWidth = -1;
    QString m_hoveredLink;
    QString m_hoveredLinkText;
    QString m_pressedLink;
    QColor m_selectionColor = QColor(143, 180, 255, 90);
    QList<Run> m_runs;
    QList<Run> *m_collecting = nullptr;
    bool m_runsStale = true;
    Caret m_anchor;
    Caret m_focus;
    bool m_selecting = false;
    QPointF m_dragPoint;
    qreal m_dragScroll = 0;
    void setDragScroll(qreal speed);

public:
    qreal dragScroll() const
    {
        return m_dragScroll;
    }

private:
    // Three clicks in a row take the whole line.
    qint64 m_lastDoubleClick = 0;

    std::unique_ptr<litehtml::context> m_context;
    litehtml::document::ptr m_document;
    QHash<litehtml::uint_ptr, QFont> m_fonts;
    litehtml::uint_ptr m_nextFont = 1;
    QHash<QString, QImage> m_images;
    QSet<QString> m_fetching;
    int m_htmlGeneration = 0;
    // Pictures from the web that have arrived but wait for the next layout,
    // which takes every arrival of the last 100 ms at once.
    QSet<QString> m_unplaced;
    QTimer m_placeTimer;
    // When each placed picture started to fade in, and the frame clock
    // that runs only while one is fading.
    QHash<QString, qint64> m_fadeStart;
    QTimer m_fadeTimer;
    // Pictures already scaled to the screen's pixels (cost in KB), so a
    // frame of scrolling only copies them.
    QCache<QString, QImage> m_scaled{96 * 1024};
    // Each word laid out once, by font and text, instead of every frame.
    QHash<QString, QStaticText> m_staticText;
    // Backgrounds painted so far in this frame, for the colour behind a word.
    QList<QPair<QRectF, QColor>> m_backs;
    QHash<quint64, QRgb> m_readable;
    // The dark sheet's colours, worked out once per colour the message
    // uses, and what the page itself is painted (or left) as this frame.
    QHash<QRgb, QRgb> m_darkBacks;
    QHash<QRgb, QRgb> m_darkLines;
    QHash<quint64, QRgb> m_darkInk;
    QColor m_pageBehind;
    // Transparent pictures drawn dark, which get a light plate.
    QHash<QString, bool> m_plates;
    QString m_baseUrl;
    QPainter *m_painter = nullptr;
    QStack<QRect> m_clips;
    // While printing: the part of the message that belongs on this sheet,
    // which nothing may draw outside, and where each line of text and each
    // picture sits, so a page can end between them.
    QRect m_slice;
    QList<QPair<int, int>> *m_boxes = nullptr;
    // The colour a newsletter gives its <body>, which browsers paint across
    // the whole page and litehtml only behind the body's own box.
    QColor m_pageColour;
};
