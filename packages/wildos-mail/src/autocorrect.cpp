#include "autocorrect.h"

#include <QDir>
#include <QFile>
#include <QLocale>
#include <QSettings>
#include <QTextLayout>
#include <QTextList>
#include <QTextTable>
#include <QXmlStreamReader>
#include <QtEndian>

#include <gio/gio.h>

namespace
{
const QString openers = QStringLiteral("([{\"'\u201c\u2018\u00ab\u201e\u00bf\u00a1");
const QString closers = QStringLiteral(".,;:!?)]}\"'\u201d\u2019\u00bb\u2026");

bool apostrophe(QChar c)
{
    return c == QLatin1Char('\'') || c == QChar(0x2019);
}

QString straight(QString word)
{
    return word.replace(QChar(0x2019), QLatin1Char('\''));
}

bool isWord(const QString &text)
{
    bool letters = false;
    for (const QChar c : text) {
        if (c.isLetter()) {
            letters = true;
        } else if (!c.isMark() && !apostrophe(c)) {
            return false;
        }
    }
    return letters;
}

// Scripts where a sentence starts with a capital. Georgian has capitals too,
// but nobody starts a sentence with one.
bool hasCapitals(QChar c)
{
    switch (c.script()) {
    case QChar::Script_Latin:
    case QChar::Script_Cyrillic:
    case QChar::Script_Greek:
    case QChar::Script_Armenian:
        return true;
    default:
        return false;
    }
}

QString capitalised(const QString &word, const QString &language)
{
    return QLocale(language).toUpper(word.left(1)) + word.mid(1);
}

// Typos nobody means, for a PC without LibreOffice.
const char *const englishTypos =
    "abotu about;abscence absence;accomodate accommodate;accomodation accommodation;accross across;acheive achieve;acheived achieved;"
    "acknowlege acknowledge;acn can;acommodate accommodate;actualy actually;actualyl actually;addres address;adress address;adn and;advertisment advertisement;"
    "agian again;agreeement agreement;ahve have;alot a lot;alreayd already;alredy already;alwasy always;alwyas always;amde made;amny many;anbd and;"
    "aparent apparent;apparantly apparently;appearence appearance;aply apply;appologies apologies;appreicate appreciate;arguement argument;arn't aren't;"
    "arrangment arrangement;asthe as the;availabe available;availible available;avaliable available;awya away;baout about;beacuse because;"
    "becasue because;becaus because;becuase because;becuse because;befoer before;begining beginning;beleive believe;belive believe;benifit benefit;"
    "buisness business;busness business;bussiness business;calender calendar;cant can't;catagory category;chekc check;claer clear;"
    "comany company;comapny company;comming coming;commitee committee;comittee committee;completly completely;concious conscious;"
    "confrim confirm;congradulations congratulations;cna can;coudl could;coudn't couldn't;couldnt couldn't;could'nt couldn't;"
    "curently currently;definately definitely;definatly definitely;definitly definitely;desicion decision;develope develop;diference difference;"
    "diffrent different;didnt didn't;did'nt didn't;doesnt doesn't;does'nt doesn't;doign doing;dont don't;do'nt don't;embarass embarrass;enviroment environment;"
    "esle else;especialy especially;exactely exactly;exellent excellent;excelent excellent;existance existence;experiance experience;familar familiar;"
    "feild field;finaly finally;foriegn foreign;foward forward;freind friend;friday Friday;fro for;frome from;fwe few;garantee guarantee;"
    "geting getting;goign going;goverment government;gonig going;grammer grammar;gruop group;hadnt hadn't;happend happened;hasnt hasn't;havent haven't;"
    "haev have;hda had;hearign hearing;helo hello;hera here;hlep help;hsa has;hte the;htere there;hting thing;htis this;hvae have;hwo how;"
    "idae idea;imediately immediately;immediatly immediately;improvment improvement;independant independent;infomation information;informaiton information;"
    "intrested interested;isnt isn't;jsut just;knwo know;konw know;knowlege knowledge;lenght length;liek like;litle little;liscense license;"
    "maintenence maintenance;managment management;mkae make;monday Monday;mroe more;myu my;necesary necessary;neccessary necessary;neccesary necessary;"
    "noticable noticeable;nto not;nwe new;occassion occasion;occured occurred;occurence occurrence;occuring occurring;ocur occur;oging going;onyl only;"
    "oportunity opportunity;oppertunity opportunity;orignal original;otehr other;ouput output;peice piece;peopel people;perhasp perhaps;permanant permanent;"
    "pleae please;plesae please;posible possible;possable possible;prefered preferred;presense presence;probelm problem;probaly probably;probablly probably;"
    "proccess process;profesional professional;publically publicly;questoin question;quesiton question;realy really;reccomend recommend;recomend recommend;"
    "recieve receive;recieved received;recieving receiving;refered referred;relevent relevant;reponse response;responce response;resturant restaurant;"
    "saturday Saturday;scedule schedule;sceduled scheduled;seperate separate;seperately separately;shcedule schedule;shoudl should;shouldnt shouldn't;"
    "similiar similar;simpyl simply;sincerly sincerely;soem some;somethign something;soemthing something;speach speech;strenght strength;succesful successful;"
    "successfull successful;sucess success;sunday Sunday;suprise surprise;taht that;tahn than;tath that;teh the;tehn then;tehy they;thansk thanks;"
    "thats that's;thna than;theri their;ther there;thier their;thign thing;thigns things;thikn think;thnaks thanks;thsi this;thta that;thursday Thursday;"
    "tiem time;tihs this;tje the;tjhe the;todya today;tommorow tomorrow;tommorrow tomorrow;tomorow tomorrow;tongiht tonight;truely truly;"
    "tuesday Tuesday;tyr try;unfortunatly unfortunately;untill until;usualy usually;vrey very;waht what;wasnt wasn't;watn want;wehn when;werent weren't;"
    "wednesday Wednesday;wierd weird;whcih which;whihc which;wich which;wiht with;wihtout without;wnat want;wouldnt wouldn't;woudl would;writting writing;"
    "wtih with;yera year;yeras years;yoru your;youre you're;yuo you";
const char *const englishAbbreviations =
    "a.m. acct. approx. appt. apr. apt. assoc. asst. aug. ave. avg. cf. cl. co. col. cont. corp. ct. dec. dept. div. dr. e.g. ed. eds. eq. esp. est. etc. ex. excl. ext. "
    "feb. fig. figs. fri. ft. gen. gov. govt. hon. hr. hrs. i.e. ibid. inc. incl. ins. jan. jr. jul. jun. lb. lbs. lt. ltd. mar. max. messrs. mfg. mgr. min. mins. misc. mon. "
    "mr. mrs. ms. mt. mtg. nat. no. nos. nov. oct. op. orig. oz. p.m. para. pg. ph. pl. plc. pp. prev. prof. pt. pty. qty. rd. re. rec. ref. refs. reg. rep. req. rev. "
    "rm. sat. sec. secs. sep. sept. sgt. sq. sr. st. sun. tel. temp. thu. thur. thurs. tue. tues. univ. viz. vol. vols. vs. wed. wk. yr. yrs.";

// One file out of LibreOffice's word list, which is a zip.
QByteArray unpacked(const QByteArray &zip, const QByteArray &name)
{
    const auto *data = reinterpret_cast<const uchar *>(zip.constData());
    const qsizetype size = zip.size();
    const qsizetype end = zip.lastIndexOf(QByteArray("PK\x05\x06", 4));
    if (end < 0 || end + 22 > size) {
        return {};
    }
    qsizetype at = qFromLittleEndian<quint32>(data + end + 16);
    for (int left = qFromLittleEndian<quint16>(data + end + 10); left > 0 && at + 46 <= size; --left) {
        const auto method = qFromLittleEndian<quint16>(data + at + 10);
        const qsizetype packed = qFromLittleEndian<quint32>(data + at + 20);
        const qsizetype full = qFromLittleEndian<quint32>(data + at + 24);
        const qsizetype nameSize = qFromLittleEndian<quint16>(data + at + 28);
        const qsizetype local = qFromLittleEndian<quint32>(data + at + 42);
        if (zip.mid(at + 46, nameSize) != name) {
            at += 46 + nameSize + qFromLittleEndian<quint16>(data + at + 30) + qFromLittleEndian<quint16>(data + at + 32);
            continue;
        }
        if (local + 30 > size || full > 8 * 1024 * 1024) {
            return {};
        }
        const qsizetype from = local + 30 + qFromLittleEndian<quint16>(data + local + 26) + qFromLittleEndian<quint16>(data + local + 28);
        const QByteArray body = zip.mid(from, packed);
        if (method == 0) {
            return body;
        }
        if (method != 8 || body.isEmpty() || full == 0) {
            return {};
        }
        QByteArray out(full, Qt::Uninitialized);
        GConverter *inflate = G_CONVERTER(g_zlib_decompressor_new(G_ZLIB_COMPRESSOR_FORMAT_RAW));
        gsize read = 0, written = 0;
        qsizetype in = 0, done = 0;
        GConverterResult result = G_CONVERTER_CONVERTED;
        while (result == G_CONVERTER_CONVERTED && in < body.size() && done < full) {
            result = g_converter_convert(inflate, body.constData() + in, gsize(body.size() - in), out.data() + done, gsize(full - done), G_CONVERTER_INPUT_AT_END, &read, &written, nullptr);
            in += qsizetype(read);
            done += qsizetype(written);
        }
        g_object_unref(inflate);
        return result == G_CONVERTER_ERROR ? QByteArray() : out.left(done);
    }
    return {};
}

QList<QPair<QString, QString>> entries(const QByteArray &xml)
{
    QList<QPair<QString, QString>> out;
    const QString space = QStringLiteral("http://openoffice.org/2001/block-list");
    QXmlStreamReader reader(xml);
    while (!reader.atEnd()) {
        if (reader.readNext() == QXmlStreamReader::StartElement && reader.name() == QLatin1String("block")) {
            const auto a = reader.attributes();
            out.append({a.value(space, QStringLiteral("abbreviated-name")).toString(), a.value(space, QStringLiteral("name")).toString()});
        }
    }
    return out;
}

// LibreOffice names its lists "acor_en-GB.dat" and "acor_de.dat". One for
// the language in another country does where there is only that one.
QString listFile(const QString &language)
{
    const QDir dir(QStringLiteral("/usr/lib/libreoffice/share/autocorr"));
    const QString code = language.section(QLatin1Char('_'), 0, 0);
    QString exact = language;
    exact.replace(QLatin1Char('_'), QLatin1Char('-'));
    for (const QString &name : {exact, code, code == QLatin1String("en") ? QStringLiteral("en-GB") : QString()}) {
        const QString file = QStringLiteral("acor_%1.dat").arg(name);
        if (!name.isEmpty() && dir.exists(file)) {
            return dir.filePath(file);
        }
    }
    const QStringList others = dir.entryList({QStringLiteral("acor_%1-*.dat").arg(code)}, QDir::Files);
    return others.size() == 1 ? dir.filePath(others.first()) : QString();
}

AutoCorrect::Lists listsFor(const QString &language)
{
    static QHash<QString, AutoCorrect::Lists> read;
    if (const auto it = read.constFind(language); it != read.cend()) {
        return *it;
    }
    AutoCorrect::Lists lists;
    if (language.startsWith(QLatin1String("en"))) {
        for (const QString &pair : QString::fromLatin1(englishTypos).split(QLatin1Char(';'))) {
            lists.typos.insert(pair.section(QLatin1Char(' '), 0, 0), pair.section(QLatin1Char(' '), 1));
        }
        const QStringList known = QString::fromLatin1(englishAbbreviations).split(QLatin1Char(' '));
        lists.abbreviations = QSet<QString>(known.cbegin(), known.cend());
    }
    QFile file(listFile(language));
    if (!file.fileName().isEmpty() && file.size() < 4 * 1024 * 1024 && file.open(QIODevice::ReadOnly)) {
        const QByteArray zip = file.readAll();
        // Its symbols, ":smile:" and "1/2", are not typing mistakes.
        for (const auto &[from, to] : entries(unpacked(zip, "DocumentList.xml"))) {
            if (isWord(from) && isWord(QString(to).remove(QLatin1Char(' ')).remove(QLatin1Char('-')))) {
                lists.typos.insert(straight(from), straight(to));
            }
        }
        for (const auto &entry : entries(unpacked(zip, "SentenceExceptList.xml"))) {
            lists.abbreviations.insert(entry.first.toLower());
        }
        for (const auto &entry : entries(unpacked(zip, "WordExceptList.xml"))) {
            lists.initials.insert(straight(entry.first));
        }
    }
    read.insert(language, lists);
    return lists;
}
}

void AutoCorrect::setDocument(QQuickTextDocument *document)
{
    if (document == m_document) {
        return;
    }
    if (m_document) {
        disconnect(m_document->textDocument(), nullptr, this, nullptr);
    }
    m_document = document;
    m_changes.clear();
    if (document) {
        connect(document->textDocument(), &QTextDocument::contentsChange, this, &AutoCorrect::changed);
    }
    Q_EMIT documentChanged();
}

void AutoCorrect::changed(int position, int removed, int added)
{
    if (m_working || !m_document) {
        return;
    }
    QTextDocument *doc = m_document->textDocument();
    const bool wasFresh = m_fresh;
    m_fresh = false;
    if (doc->isEmpty()) {
        // Not from in here: a document being cleared puts back the cursors it
        // had once this returns, and would go on using ones let go of now.
        QMetaObject::invokeMethod(this, [this]() {
            m_changes.clear();
        }, Qt::QueuedConnection);
        return;
    }
    // One character put in is typing. Redo can do that too, but leaves more
    // to redo or puts back a word already seen.
    if (removed != 0 || added != 1 || doc->isRedoAvailable()) {
        return;
    }
    const QChar c = doc->characterAt(position);
    // The full stop was in the middle of an address or a file name.
    const bool runsOn = wasFresh && m_atStop && (c.isLetterOrNumber() || c == QLatin1Char('/'))
        && position == m_changes.last().at.position() + m_changes.last().now.size() + 1;
    static const QString marks = QStringLiteral(".,;:!?)");
    if (!runsOn && !c.isSpace() && c != QChar::ParagraphSeparator && c != QChar::LineSeparator && !marks.contains(c)) {
        return;
    }
    QTextCursor before(doc);
    before.setPosition(position);
    before.setKeepPositionOnInsert(true);
    // After the edit has finished, not in the middle of it.
    QMetaObject::invokeMethod(this, [this, before, runsOn]() {
        if (!m_document || before.isNull() || (runsOn && m_changes.isEmpty())) {
            return;
        }
        if (runsOn) {
            const Change last = m_changes.last();
            replace(last.at.position(), last.now, last.typed);
        } else {
            finished(before);
        }
    }, Qt::QueuedConnection);
}

void AutoCorrect::finished(const QTextCursor &before)
{
    if (!m_spelling || !m_spelling->hasDictionary() || !QSettings().value(QStringLiteral("writing/autocorrect"), true).toBool()) {
        return;
    }
    QTextDocument *doc = m_document->textDocument();
    const QTextBlock block = before.block();
    const int original = m_spelling->originalAt();
    if ((original >= 0 && block.position() >= original) || !block.layout()->preeditAreaText().isEmpty()) {
        return;
    }
    const QChar after = doc->characterAt(before.position());
    const QString text = block.text();
    const int end = before.positionInBlock();
    int start = end;
    while (start > 0 && !text.at(start - 1).isSpace() && text.at(start - 1) != QChar::ObjectReplacementCharacter && text.at(start - 1) != QChar::LineSeparator) {
        --start;
    }
    const QString raw = text.mid(start, end - start);
    int from = 0;
    int until = int(raw.size());
    while (from < until && openers.contains(raw.at(from))) {
        ++from;
    }
    while (until > from && closers.contains(raw.at(until - 1))) {
        --until;
    }
    const QString word = raw.mid(from, until - from);
    if (!isWord(word)) {
        return;
    }
    const int at = block.position() + start + from;
    for (const int look : {at + 1, at + int(word.size())}) {
        QTextCursor c(doc);
        c.setPosition(look);
        const QTextCharFormat format = c.charFormat();
        const QString family = format.fontFamilies().toStringList().value(0);
        if (format.isAnchor() || format.fontFixedPitch() || family.contains(QLatin1String("Courier")) || family.contains(QLatin1String("Mono"))) {
            return;
        }
    }
    for (const Change &change : std::as_const(m_changes)) {
        if (change.at.position() == at && change.typed == word) {
            return;
        }
    }
    if (m_language != m_spelling->language()) {
        m_language = m_spelling->language();
        m_lists = listsFor(m_language);
    }
    const QString right = corrected(word, raw, after, block, start);
    if (right == word) {
        return;
    }
    replace(at, word, right);
    QTextCursor held(doc);
    held.setPosition(at);
    held.setKeepPositionOnInsert(true);
    m_changes.append({held, word, right});
    m_fresh = true;
    m_atStop = after == QLatin1Char('.') || after == QLatin1Char(':');
}

QString AutoCorrect::typo(const QString &word) const
{
    // Capitals throughout are initials as often as not.
    if (word.size() > 1 && word == word.toUpper()) {
        return word;
    }
    const QString key = straight(word);
    QString found = m_lists.typos.value(key);
    if (found.isEmpty()) {
        const QString small = key.toLower();
        if (small == key || key != capitalised(small, m_language)) {
            return word;
        }
        found = m_lists.typos.value(small);
        if (found.isEmpty()) {
            return word;
        }
        found = capitalised(found, m_language);
    }
    if (m_spelling->misspelt(word) && (found.contains(QLatin1Char(' ')) || !m_spelling->misspelt(found))) {
        return word.contains(QChar(0x2019)) ? found.replace(QLatin1Char('\''), QChar(0x2019)) : found;
    }
    return word;
}

QString AutoCorrect::corrected(const QString &word, const QString &raw, QChar after, const QTextBlock &block, int rawStart) const
{
    const bool english = m_language.startsWith(QLatin1String("en"));
    static const QSet<QString> own{QStringLiteral("i"), QStringLiteral("i'm"), QStringLiteral("i'll"), QStringLiteral("i've"), QStringLiteral("i'd")};
    if (english && own.contains(straight(word))) {
        // "i.e.", and "(i)" or "i." numbering a list, aren't about anyone.
        const bool numbering = word.size() == 1
            && (after == QLatin1Char('.') || after == QLatin1Char(')') || raw.startsWith(QLatin1Char('(')) || raw.endsWith(QLatin1Char(')'))
                || (raw.endsWith(QLatin1Char('.')) && rawStart == 0));
        return numbering ? word : QLatin1Char('I') + word.mid(1);
    }

    QString now = typo(word);
    if (now == word && word.size() > 2 && word.at(0).isUpper() && word.at(1).isUpper() && word.mid(2) == word.mid(2).toLower() && word.at(2).isLetter()
        && m_spelling->misspelt(word) && !m_lists.initials.contains(straight(word))) {
        const QString one = word.left(1) + word.mid(1).toLower();
        const QString mended = typo(one);
        if (mended != one || !m_spelling->misspelt(one)) {
            now = mended;
        }
    }

    // A word the dictionary has, so "npm" and "iphone" are left alone.
    const bool known = now.size() == 1 ? (english ? now == QLatin1String("a") : m_spelling->knows(now)) : !m_spelling->misspelt(now) || !m_spelling->misspelt(capitalised(now, m_language));
    if (now == now.toLower() && hasCapitals(now.at(0)) && (known || now.contains(QLatin1Char(' '))) && !(raw.at(0) == QLatin1Char('\'') || raw.at(0) == QChar(0x2018))
        // Dutch "ijs" takes both letters.
        && !(m_language.startsWith(QLatin1String("nl")) && now.startsWith(QLatin1String("ij"))) && startsSentence(block, rawStart)) {
        now = capitalised(now, m_language);
    }
    return now;
}

bool AutoCorrect::startsSentence(const QTextBlock &block, int at) const
{
    const QString before = block.text().left(at).trimmed();
    if (before.isEmpty()) {
        // A line of an address, a poem or a table goes on as it likes.
        if (block.text().left(at).contains(QChar::LineSeparator) || block.textList() || QTextCursor(block).currentTable()) {
            return false;
        }
        QTextBlock above = block.previous();
        while (above.isValid() && above.text().trimmed().isEmpty()) {
            above = above.previous();
        }
        // "Liebe Anna," and in most languages the sentence carries on.
        return !above.isValid() || !above.text().trimmed().endsWith(QLatin1Char(',')) || m_language.startsWith(QLatin1String("en"));
    }
    if (block.text().left(at).lastIndexOf(QChar::LineSeparator) > block.text().left(at).lastIndexOf(before.last(1))) {
        return false;
    }
    int start = int(before.size());
    while (start > 0 && !before.at(start - 1).isSpace()) {
        --start;
    }
    return endsSentence(before.mid(start));
}

bool AutoCorrect::endsSentence(const QString &token) const
{
    const QChar last = token.back();
    if (last == QLatin1Char('!') || last == QLatin1Char('?')) {
        return true;
    }
    if (last != QLatin1Char('.') || m_lists.abbreviations.isEmpty() || m_lists.abbreviations.contains(token.toLower())) {
        return false;
    }
    // "J. Smith", "3. ", "e.g." and "notes.txt." end nothing for certain, nor
    // does a word the dictionary doesn't have.
    int from = 0;
    while (from < token.size() && openers.contains(token.at(from))) {
        ++from;
    }
    const QString word = token.mid(from, token.size() - from - 1);
    return word.size() > 1 && isWord(word) && !m_lists.abbreviations.contains(word.toLower() + QLatin1Char('.')) && !m_spelling->misspelt(word);
}

// Only the letters that differ, so the rest keep their formatting.
void AutoCorrect::replace(int start, const QString &was, const QString &with)
{
    QTextDocument *doc = m_document->textDocument();
    int same = 0;
    while (same < was.size() && same < with.size() && was.at(same) == with.at(same)) {
        ++same;
    }
    int tail = 0;
    while (tail < was.size() - same && tail < with.size() - same && was.at(was.size() - 1 - tail) == with.at(with.size() - 1 - tail)) {
        ++tail;
    }
    QTextCursor c(doc);
    c.setPosition(start + 1);
    const QTextCharFormat format = c.charFormat();
    c.setPosition(start + same);
    c.setPosition(start + int(was.size()) - tail, QTextCursor::KeepAnchor);
    m_working = true;
    c.beginEditBlock();
    c.insertText(with.mid(same, with.size() - same - tail), format);
    c.endEditBlock();
    m_working = false;
}

bool AutoCorrect::putBack()
{
    if (!m_fresh || !m_document || !m_document->textDocument()->isUndoAvailable()) {
        return false;
    }
    m_fresh = false;
    m_working = true;
    m_document->textDocument()->undo();
    m_working = false;
    return true;
}
