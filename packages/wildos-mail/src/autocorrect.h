#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QQuickTextDocument>
#include <QSet>
#include <QTextBlock>
#include <QTextCursor>
#include <QtQml/qqmlregistration.h>

#include "spellcheck.h"

// Puts typing mistakes right in the message being written once the word is
// finished, as Outlook does: common typos, "TWo" capitals, English "i", and
// the capital that starts a sentence. It works in the language spelling is
// checked in, on words its dictionary doesn't have, so a word that is right
// is never changed. The lists are LibreOffice's when it is installed, with a
// short one of Mail's own for English.
//
// Each correction is an undo step of its own after the space or full stop
// that finished the word, and a word put back is left alone from then on.
class AutoCorrect : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QQuickTextDocument *document READ document WRITE setDocument NOTIFY documentChanged)
    Q_PROPERTY(SpellCheck *spelling MEMBER m_spelling NOTIFY spellingChanged)

public:
    using QObject::QObject;

    QQuickTextDocument *document() const
    {
        return m_document;
    }
    void setDocument(QQuickTextDocument *document);
    // Ctrl+Z straight after a correction: what was typed comes back and the
    // caret stays after it. False when there is nothing of ours to undo.
    Q_INVOKABLE bool putBack();

    struct Lists {
        QHash<QString, QString> typos;
        // "approx.", "Mr.": a full stop that ends no sentence.
        QSet<QString> abbreviations;
        // "CDs", "MHz".
        QSet<QString> initials;
    };

Q_SIGNALS:
    void documentChanged();
    void spellingChanged();

private:
    struct Change {
        QTextCursor at;
        QString typed;
        QString now;
    };

    void changed(int position, int removed, int added);
    void finished(const QTextCursor &before);
    // What a word should have been, or the word itself.
    QString corrected(const QString &word, const QString &raw, QChar after, const QTextBlock &block, int rawStart) const;
    QString typo(const QString &word) const;
    bool startsSentence(const QTextBlock &block, int at) const;
    bool endsSentence(const QString &token) const;
    void replace(int start, const QString &was, const QString &with);

    QPointer<QQuickTextDocument> m_document;
    QPointer<SpellCheck> m_spelling;
    QList<Change> m_changes;
    Lists m_lists;
    QString m_language;
    // The last thing to happen to the text was a correction.
    bool m_fresh = false;
    // It was made at a full stop, which may turn out to be "example.com".
    bool m_atStop = false;
    bool m_working = false;
};
