#include "pysource.h"

#include "texts.h"

namespace Py {

namespace {

// Past a string that starts at i, prefix not included, or -1 when it is open.
int skipString(const QString &s, int i, int end, bool raw, QString *value = nullptr) {
    const QChar quote = s[i];
    const bool triple = i + 2 < end && s[i + 1] == quote && s[i + 2] == quote;
    i += triple ? 3 : 1;
    while (i < end) {
        const QChar c = s[i];
        if (c == '\\' && i + 1 < end) {
            const QChar next = s[i + 1];
            if (value) {
                if (raw) {
                    *value += c;
                    *value += next;
                } else if (next == 'n') {
                    *value += '\n';
                } else if (next == 't') {
                    *value += '\t';
                } else if (const int digits = next == 'x' ? 2 : next == 'u' ? 4 : next == 'U' ? 8 : 0; digits > 0) {
                    bool ok = false;
                    const char32_t code = i + 2 + digits <= end ? s.mid(i + 2, digits).toUInt(&ok, 16) : 0;
                    if (!ok || code > 0x10FFFF)
                        return -1;
                    *value += QString::fromUcs4(&code, 1);
                    i += 2 + digits;
                    continue;
                } else if (next == '\n') {
                    // A line continued inside the string.
                } else if (next == '\\' || next == '\'' || next == '"') {
                    *value += next;
                } else {
                    *value += c;
                    *value += next;
                }
            }
            i += 2;
            continue;
        }
        if (triple ? c == quote && i + 2 < end && s[i + 1] == quote && s[i + 2] == quote : c == quote)
            return i + (triple ? 3 : 1);
        if (!triple && c == '\n')
            return -1;
        if (value)
            *value += c;
        ++i;
    }
    return -1;
}

bool isNameStart(QChar c) { return c.isLetter() || c == '_'; }
bool isNamePart(QChar c) { return c.isLetterOrNumber() || c == '_'; }

class Parser {
public:
    Parser(const QString &source, int start, int end) : s(source), i(start), m_end(end) {}

    Node whole() {
        const int start = i;
        Node node = sum();
        skipSpace();
        if (i < m_end || m_failed)
            return other(start, m_end);
        return node;
    }

private:
    Node other(int start, int end) {
        Node node;
        node.start = start;
        node.end = end;
        return node;
    }
    Node fail(int start) {
        m_failed = true;
        return other(start, m_end);
    }

    void skipSpace() {
        while (i < m_end) {
            if (s[i].isSpace() || (s[i] == '\\' && i + 1 < m_end && s[i + 1] == '\n'))
                ++i;
            else if (s[i] == '#')
                while (i < m_end && s[i] != '\n')
                    ++i;
            else
                break;
        }
    }
    QChar peek() {
        skipSpace();
        return i < m_end ? s[i] : QChar();
    }
    bool ahead(const char *text) { return s.mid(i, int(qstrlen(text))) == QLatin1String(text); }

    Node binary(Node left, const QString &op, Node right) {
        Node node;
        node.kind = Node::Binary;
        node.text = op;
        node.start = left.start;
        node.end = right.end;
        node.children = {left, right};
        return node;
    }
    Node sum() {
        // Deep nesting would run out of stack long before it meant anything.
        if (++m_depth > 200)
            return fail(i);
        Node left = product();
        for (QChar c = peek(); !m_failed && (c == '+' || c == '-'); c = peek()) {
            ++i;
            left = binary(left, c, product());
        }
        --m_depth;
        return left;
    }
    Node product() {
        Node left = unary();
        for (QChar c = peek(); !m_failed && (c == '*' || c == '/' || c == '%') && !ahead("**") && !ahead("//"); c = peek()) {
            ++i;
            left = binary(left, c, unary());
        }
        return left;
    }
    Node unary() {
        const QChar c = peek();
        if (c == '-' || c == '+') {
            if (++m_depth > 200)
                return fail(i);
            Node node;
            node.kind = Node::Unary;
            node.text = c;
            node.start = i++;
            node.children = {unary()};
            node.end = node.children[0].end;
            --m_depth;
            return node;
        }
        Node base = postfix();
        if (peek() == '*' && ahead("**")) {
            i += 2;
            return binary(base, "**", unary());
        }
        return base;
    }
    Node postfix() {
        Node node = atom();
        while (!m_failed) {
            const QChar c = peek();
            if (c == '.') {
                ++i;
                skipSpace();
                if (i >= m_end || !isNameStart(s[i]))
                    return fail(node.start);
                const int from = i;
                while (i < m_end && isNamePart(s[i]))
                    ++i;
                Node attribute;
                attribute.kind = Node::Attribute;
                attribute.text = s.mid(from, i - from);
                attribute.start = node.start;
                attribute.end = i;
                attribute.children = {node};
                node = attribute;
            } else if (c == '(') {
                node = call(node);
            } else if (c == '[') {
                Node index;
                index.kind = Node::Index;
                index.start = node.start;
                ++i;
                const Node at = sum();
                if (m_failed || peek() != ']')
                    return fail(node.start);
                index.children = {node, at};
                index.end = ++i;
                node = index;
            } else {
                break;
            }
        }
        return node;
    }
    Node call(const Node &callee) {
        Node node;
        node.kind = Node::Call;
        node.start = callee.start;
        node.children = {callee};
        ++i;
        while (peek() != ')') {
            if (i >= m_end)
                return fail(node.start);
            QString keyword;
            if (isNameStart(s[i])) {
                int j = i;
                while (j < m_end && isNamePart(s[j]))
                    ++j;
                const int nameEnd = j;
                while (j < m_end && s[j].isSpace())
                    ++j;
                if (j < m_end && s[j] == '=' && (j + 1 >= m_end || s[j + 1] != '=')) {
                    keyword = s.mid(i, nameEnd - i);
                    i = j + 1;
                }
            }
            Node argument = this->argument();
            argument.keyword = keyword;
            node.children << argument;
            if (peek() == ',')
                ++i;
            else if (peek() != ')')
                return fail(node.start);
        }
        node.close = i;
        node.end = ++i;
        return node;
    }
    // An argument or a list's item. One that isn't understood (a lambda, a
    // comparison) is skipped to its comma, so its neighbors still count.
    Node argument() {
        skipSpace();
        const int start = i;
        Node node = sum();
        const QChar next = peek();
        if (!m_failed && (next == ',' || next == ')' || next == ']'))
            return node;
        m_failed = false;
        m_depth = 0;
        i = start;
        int depth = 0;
        while (i < m_end) {
            const QChar c = s[i];
            if (c == '"' || c == '\'') {
                const int after = skipString(s, i, m_end, false);
                if (after < 0)
                    return fail(start);
                i = after;
                continue;
            }
            if (c == '(' || c == '[' || c == '{')
                ++depth;
            else if (c == ')' || c == ']' || c == '}') {
                if (depth-- == 0)
                    break;
            } else if (c == ',' && depth == 0)
                break;
            ++i;
        }
        // Nothing where a value should be, as in f(,): give up on the call.
        if (i == start)
            return fail(start);
        return other(start, i);
    }
    Node atom() {
        const QChar c = peek();
        const int start = i;
        if (i >= m_end)
            return fail(start);
        Node node;
        node.start = start;
        if (c.isDigit() || (c == '.' && i + 1 < m_end && s[i + 1].isDigit())) {
            while (i < m_end && (s[i].isLetterOrNumber() || s[i] == '.' || s[i] == '_'
                                 || ((s[i] == '-' || s[i] == '+') && s[i - 1].toLower() == 'e')))
                ++i;
            bool ok = false;
            node.kind = Node::Number;
            node.number = s.mid(start, i - start).remove('_').toDouble(&ok);
            node.end = i;
            return ok ? node : fail(start);
        }
        if (isNameStart(c)) {
            while (i < m_end && isNamePart(s[i]))
                ++i;
            const QString word = s.mid(start, i - start);
            if (i < m_end && (s[i] == '"' || s[i] == '\'')) {
                const QString prefix = word.toLower();
                // An f-string's value is only known when Python runs it.
                if (prefix == "r" || prefix == "u")
                    return string(start, prefix == "r");
                return fail(start);
            }
            if (word == "lambda") {
                // Of one parameter, as a graph's is.
                skipSpace();
                const int from = i;
                while (i < m_end && isNamePart(s[i]))
                    ++i;
                node.text = s.mid(from, i - from);
                if (node.text.isEmpty() || peek() != ':')
                    return fail(start);
                ++i;
                node.children = {sum()};
                node.kind = Node::Lambda;
                node.end = node.children[0].end;
                return node;
            }
            static const QStringList reserved{"not", "if", "else", "for", "in", "and", "or", "is", "await", "yield"};
            if (reserved.contains(word))
                return fail(start);
            node.kind = Node::Name;
            node.text = word;
            node.end = i;
            return node;
        }
        if (c == '"' || c == '\'')
            return string(start, false);
        if (c == '(' || c == '[') {
            const QChar close = c == '(' ? ')' : ']';
            ++i;
            node.kind = Node::List;
            bool comma = false;
            while (peek() != close) {
                if (i >= m_end)
                    return fail(start);
                node.children << argument();
                if (m_failed)
                    return fail(start);
                if (peek() == ',') {
                    comma = true;
                    ++i;
                } else if (peek() != close) {
                    return fail(start);
                }
            }
            node.end = ++i;
            if (c == '(' && !comma && node.children.size() == 1) {
                // Only brackets round a value: it keeps them in its range.
                Node inner = node.children[0];
                inner.start = node.start;
                inner.end = node.end;
                return inner;
            }
            return node;
        }
        return fail(start);
    }
    Node string(int start, bool raw) {
        Node node;
        node.kind = Node::String;
        node.start = start;
        do {
            const int after = skipString(s, i, m_end, raw, &node.text);
            if (after < 0)
                return fail(start);
            i = node.end = after;
            raw = false;
        } while (peek() == '"' || peek() == '\'');
        return node;
    }

    const QString &s;
    int i;
    int m_end;
    int m_depth = 0;
    bool m_failed = false;
};

} // namespace

const Node *Node::argument(const QString &name) const {
    for (int i = 1; i < children.size(); ++i)
        if (children[i].keyword == name)
            return &children[i];
    return nullptr;
}

QList<const Node *> Node::positional() const {
    QList<const Node *> found;
    for (int i = 1; i < children.size(); ++i)
        if (children[i].keyword.isEmpty())
            found << &children[i];
    return found;
}

QList<Statement> statements(const QString &s, Problem *problem) {
    QList<Statement> found;
    int i = 0, line = 1;
    const int size = int(s.size());
    while (i < size) {
        int indent = 0;
        while (i < size && (s[i] == ' ' || s[i] == '\t'))
            indent += s[i++] == '\t' ? 8 - indent % 8 : 1;
        Statement statement;
        statement.start = i;
        statement.end = i;
        statement.indent = indent;
        statement.line = line;
        QList<QPair<QChar, int>> open;
        bool ended = false;
        while (i < size && !ended) {
            const QChar c = s[i];
            if (c == '\n') {
                ++line;
                ++i;
                ended = open.isEmpty();
            } else if (c == '\\' && i + 1 < size && s[i + 1] == '\n') {
                ++line;
                i += 2;
            } else if (c == '#') {
                while (i < size && s[i] != '\n')
                    ++i;
            } else if (c == '"' || c == '\'') {
                const bool raw = i > statement.start && s[i - 1].toLower() == 'r';
                const int after = skipString(s, i, size, raw);
                if (after < 0) {
                    *problem = {Texts::tr("A text is missing its closing quote"), line};
                    return {};
                }
                line += int(QStringView(s).mid(i, after - i).count('\n'));
                i = statement.end = after;
            } else {
                if (c == '(' || c == '[' || c == '{') {
                    open.append({c, line});
                } else if (c == ')' || c == ']' || c == '}') {
                    const QChar wants = c == ')' ? '(' : c == ']' ? '[' : '{';
                    if (open.isEmpty() || open.last().first != wants) {
                        *problem = {Texts::tr("A closing bracket has no opening one"), line};
                        return {};
                    }
                    open.removeLast();
                }
                ++i;
                if (!c.isSpace())
                    statement.end = i;
            }
        }
        if (!open.isEmpty()) {
            *problem = {Texts::tr("A bracket is never closed"), open.last().second};
            return {};
        }
        if (statement.end > statement.start)
            found << statement;
    }
    return found;
}

Node expression(const QString &source, int start, int end) { return Parser(source, start, end).whole(); }

int assignment(const QString &s, int start, int end) {
    int i = start;
    while (i < end && (isNamePart(s[i]) || s[i] == '.'))
        ++i;
    if (i == start)
        return -1;
    while (i < end && s[i].isSpace())
        ++i;
    return i + 1 < end && s[i] == '=' && s[i + 1] != '=' ? i : -1;
}

QString quoted(const QString &text) {
    // Typst and LaTeX are full of backslashes: a raw string keeps them as
    // written, when it can hold the text.
    if (text.contains('\\') && !text.contains('"') && !text.contains('\n') && !text.endsWith('\\'))
        return "r\"" + text + '"';
    QString escaped = text;
    escaped.replace('\\', "\\\\").replace('"', "\\\"").replace('\n', "\\n").replace('\t', "\\t").remove('\r');
    return '"' + escaped + '"';
}

} // namespace Py
