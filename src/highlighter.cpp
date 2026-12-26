#include "highlighter.h"

#include <QSet>
#include <QTextCursor>
#include <QTextDocument>

namespace {

// Qt lays out a line's color ranges in quadratic time, so a very long line
// is scanned but stays uncolored.
constexpr int longLine = 2000;

const QSet<QString> &keywords() {
    static const QSet<QString> words{
        "and",    "as",     "assert", "async", "await",  "break", "class",  "continue", "def",   "del",  "elif", "else",
        "except", "False",  "finally", "for",  "from",   "global", "if",    "import",   "in",    "is",   "lambda", "None",
        "nonlocal", "not",  "or",     "pass",  "raise",  "return", "True",  "try",      "while", "with", "yield", "self",
    };
    return words;
}

} // namespace

Highlighter::Highlighter(QTextDocument *document, Theme *theme) : QSyntaxHighlighter(document), m_theme(theme) {
    readColors();
    connect(theme, &Theme::changed, this, [this] {
        const QColor before = m_keyword.foreground().color(), comment = m_comment.foreground().color();
        readColors();
        if (before == m_keyword.foreground().color() && comment == m_comment.foreground().color())
            return;
        // As one edit, so a long text is laid out again once and not per line.
        QTextCursor cursor(this->document());
        cursor.beginEditBlock();
        rehighlight();
        cursor.endEditBlock();
    });
}

void Highlighter::readColors() {
    const QVariantMap colors = m_theme->colors();
    auto color = [&](const char *key) { return colors.value(key).value<QColor>(); };
    m_keyword.setForeground(color("accent"));
    m_comment.setForeground(m_theme->secondary());
    m_string.setForeground(color("green"));
    m_number.setForeground(color("cyan"));
    m_class.setForeground(color("blue"));
}

void Highlighter::highlightBlock(const QString &text) {
    auto paint = [&](qsizetype from, qsizetype to, const QTextCharFormat &format) {
        if (text.size() <= longLine)
            setFormat(int(from), int(to - from), format);
    };
    // The state is the triple quote left open: 1 for ''' and 2 for """.
    int open = std::max(0, previousBlockState());
    const qsizetype size = text.size();
    qsizetype i = 0, start = 0;
    while (i < size || open) {
        if (open) {
            const QString close(3, open == 1 ? '\'' : '"');
            const qsizetype end = text.indexOf(close, i);
            i = end < 0 ? size : end + 3;
            paint(start, i, m_string);
            if (end < 0)
                break;
            open = 0;
            continue;
        }
        start = i;
        const QChar c = text[i];
        if (c == '#') {
            paint(i, size, m_comment);
            break;
        }
        if (c == '"' || c == '\'') {
            if (text.mid(i, 3) == QString(3, c)) {
                open = c == '\'' ? 1 : 2;
                i += 3;
                continue;
            }
            for (++i; i < size && text[i] != c; ++i)
                if (text[i] == '\\')
                    ++i;
            i = std::min(size, i + 1);
            paint(start, i, m_string);
        } else if (c.isDigit()) {
            while (i < size && (text[i].isLetterOrNumber() || text[i] == '.' || text[i] == '_'))
                ++i;
            paint(start, i, m_number);
        } else if (c.isLetter() || c == '_') {
            while (i < size && (text[i].isLetterOrNumber() || text[i] == '_'))
                ++i;
            const QString word = text.mid(start, i - start);
            if (keywords().contains(word))
                paint(start, i, m_keyword);
            else if (word[0].isUpper() && word != word.toUpper())
                paint(start, i, m_class);
            else if (word.size() > 1 && word == word.toUpper())
                paint(start, i, m_number);
        } else {
            ++i;
        }
    }
    setCurrentBlockState(open);
}
