#pragma once

#include <QList>
#include <QString>

// Reads the part of Python that Manim scenes are mostly made of: statements,
// and expressions of literals, names, calls and arithmetic. Every node knows
// where it stands in the text, so an edit replaces just those characters.
// Anything else becomes an Other node, kept but not understood.
namespace Py {

struct Node {
    enum Kind { Number, String, Name, List, Call, Attribute, Unary, Binary, Lambda, Index, Other };
    Kind kind = Other;
    double number = 0;
    // A string's value, a name, an attribute's name, or an operator.
    QString text;
    // Index: what is counted into, then the place in it.
    // Lambda: its one parameter is the text and its body the child.
    // Call: the callee, then the arguments. Attribute: what it is read from.
    QList<Node> children;
    // Set on a call's argument given by name.
    QString keyword;
    int start = 0;
    // Past the brackets round it, if it has any.
    int end = 0;
    // Where a call's own closing bracket is.
    int close = -1;

    bool isCall(const QString &name) const {
        return kind == Call && children[0].kind == Name && children[0].text == name;
    }
    // `target.method(…)`, any target.
    bool isMethodCall() const { return kind == Call && children[0].kind == Attribute; }
    const Node *argument(const QString &keyword) const;
    // Arguments given by position.
    QList<const Node *> positional() const;
};

struct Statement {
    // The text without its indentation or a trailing comment.
    int start = 0;
    int end = 0;
    int indent = 0;
    int line = 1;
};

struct Problem {
    QString message;
    int line = 0;
};

// The logical lines: brackets and triple quotes carry on over line breaks.
QList<Statement> statements(const QString &source, Problem *problem);

// One expression that takes up the whole range, or an Other node.
Node expression(const QString &source, int start, int end);

// The `=` of a plain assignment in this range, or -1.
int assignment(const QString &source, int start, int end);

// A Python string literal for this text.
QString quoted(const QString &text);

} // namespace Py
