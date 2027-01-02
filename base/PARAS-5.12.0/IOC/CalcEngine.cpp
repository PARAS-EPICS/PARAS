// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file CalcEngine.cpp
 * @brief Expressions of the EPICS calc and calcout records (CALC, OCAL).
 *
 * Implements CalcEngine.h.
 */
#include "CalcEngine.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cstdlib>
#include <stdint.h>
#include <vector>

namespace paras {

/**
 * @brief What a node of a compiled expression is: a number, an input variable,
 *        VAL, RNDM, an operator with one, two or three operands, a function
 *        call, an assignment or a sequence (;).
 */
enum NodeKind { N_NUM, N_VAR, N_VAL, N_RNDM, N_UNARY, N_BINARY, N_TERNARY, N_CALL, N_ASSIGN, N_SEQ };

/**
 * @brief An expression is compiled once into a tree of CalcNodes (an operator
 *        with its operands as children: "A+B*2" is + (A, * (B, 2))) and then
 *        evaluated many times.
 *
 * EPICS compiles to a postfix list instead; the results are the same.
 */
struct CalcNode
{
    NodeKind kind;
    double number;
    int var;                 ///< N_VAR / N_ASSIGN: 0..11
    std::string op;          ///< operator or function name
    std::vector<std::unique_ptr<CalcNode> > kids;
    /** @brief A node of kind `k` with no operands yet. */
    explicit CalcNode(NodeKind k) : kind(k), number(0), var(0), op(), kids() {}
};

namespace {

/**
 * @brief Defined here, not taken from \<cmath>: the POSIX pi constant is a
 *        glibc extension that newlib (RTEMS) hides in strict ISO C++ mode
 *        (-std=c++17); make check-portability guards against it.
 */
constexpr double kPi = 3.14159265358979323846;

typedef std::unique_ptr<CalcNode> NodeP;

/**
 * @brief A double as a 32-bit integer for the bit operators, clamped to the
 *        int32 range (NaN gives 0).
 */
int32_t toInt(double v)
{
    if(std::isnan(v)) return 0;
    if(v >= 2147483647.0) return 2147483647;
    if(v <= -2147483648.0) return static_cast<int32_t>(-2147483647 - 1);
    return static_cast<int32_t>(v);
}

/**
 * @brief Bitwise operands: EPICS converts to a 32-bit pattern; large positive
 *        values (masks above 2^31) keep their low 32 bits.
 */
uint32_t toBits(double v)
{
    if(std::isnan(v)) return 0;
    if(v >= 0 && v < 4294967296.0) return static_cast<uint32_t>(v);
    return static_cast<uint32_t>(toInt(v));
}

/**
 * @brief A recursive-descent parser: one function per precedence level, lowest
 *        first: statements (;), assignment (:=), ternary (?:), ||, &&, | (OR),
 *        XOR, &, == !=, < <= > >=, shifts, + -, * / %, power (** or ^, right-
 *        associative), unary, primary (numbers, A..L, functions, brackets).
 *
 * Each calls the next higher level for its operands, so precedence falls out of
 * the call structure.
 */
class Parser
{
public:
    /** @brief A parser of the expression text `t`. */
    Parser(const std::string& t) : s_(t), p_(0), error_() {}

    /**
     * @brief Parse the whole expression into a tree.
     *
     * @return the tree, or null with `error` set (what and where)
     */
    NodeP parse(std::string& error)
    {
        NodeP n = statements();
        skip();
        if(error_.empty() && p_ < s_.size())
            fail("unexpected '" + std::string(1, s_[p_]) + "'");
        error = error_;
        return error_.empty() ? std::move(n) : NodeP();
    }

private:
    const std::string& s_;
    std::size_t p_;
    std::string error_;

    /** @brief Record the first error, with its position (1-based). */
    void fail(const std::string& why)
    {
        if(error_.empty())
        {
            char pos[32];
            std::snprintf(pos, sizeof pos, " at position %u", static_cast<unsigned>(p_ + 1));
            error_ = why + pos;
        }
    }
    /** @brief Skip blanks. */
    void skip() { while(p_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[p_]))) ++p_; }
    /**
     * @brief True when the text `t` comes next (after blanks); nothing is
     *        consumed.
     */
    bool peek(const char* t)
    {
        skip();
        const std::size_t n = std::strlen(t);
        return s_.compare(p_, n, t) == 0;
    }
    /**
     * @brief Consume `t` if it comes next.
     *
     * @return true when consumed
     */
    bool accept(const char* t)
    {
        if(!peek(t)) return false;
        p_ += std::strlen(t);
        return true;
    }
    /** @brief A word operator (AND, OR, XOR, NOT) not followed by a letter. */
    bool acceptWord(const char* w)
    {
        skip();
        const std::size_t n = std::strlen(w);
        if(s_.size() - p_ < n) return false;
        for(std::size_t i = 0; i < n; ++i)
            if(std::toupper(static_cast<unsigned char>(s_[p_ + i])) != w[i]) return false;
        if(p_ + n < s_.size() && std::isalnum(static_cast<unsigned char>(s_[p_ + n]))) return false;
        p_ += n;
        return true;
    }

    /** @brief A binary operator node `op` with operands `a` and `b`. */
    static NodeP binary(const std::string& op, NodeP a, NodeP b)
    {
        NodeP n(new CalcNode(N_BINARY));
        n->op = op;
        n->kids.push_back(std::move(a));
        n->kids.push_back(std::move(b));
        return n;
    }

    /**
     * @brief Statements separated by ';' (CALC allows several, the value is the
     *        last).
     */
    NodeP statements()
    {
        NodeP first = assignment();
        if(!peek(";") || !error_.empty())
            return first;
        NodeP seq(new CalcNode(N_SEQ));
        seq->kids.push_back(std::move(first));
        while(error_.empty() && accept(";"))
        {
            skip();
            if(p_ >= s_.size()) break;
            seq->kids.push_back(assignment());
        }
        return seq;
    }

    /**
     * @brief An assignment `X := expr` (to a variable A..L), or else an
     *        expression.
     */
    NodeP assignment()
    {
        skip();
        if(p_ + 1 < s_.size() && std::isalpha(static_cast<unsigned char>(s_[p_])))
        {
            const char v = static_cast<char>(std::toupper(static_cast<unsigned char>(s_[p_])));
            std::size_t q = p_ + 1;
            while(q < s_.size() && std::isspace(static_cast<unsigned char>(s_[q]))) ++q;
            if(v >= 'A' && v <= 'L' && s_.compare(q, 2, ":=") == 0 &&
               !(p_ + 1 < s_.size() && std::isalnum(static_cast<unsigned char>(s_[p_ + 1])) && p_ + 1 != q))
            {
                p_ = q + 2;
                NodeP n(new CalcNode(N_ASSIGN));
                n->var = v - 'A';
                n->kids.push_back(ternary());
                return n;
            }
        }
        return ternary();
    }

    /** @brief The conditional operator `c ? a : b`. */
    NodeP ternary()
    {
        NodeP c = logicalOr();
        if(!error_.empty() || !accept("?"))
            return c;
        NodeP a = ternary();
        if(!accept(":")) { fail("expected ':'"); return NodeP(); }
        NodeP b = ternary();
        NodeP n(new CalcNode(N_TERNARY));
        n->kids.push_back(std::move(c));
        n->kids.push_back(std::move(a));
        n->kids.push_back(std::move(b));
        return n;
    }

    /** @brief Logical or: `||`. */
    NodeP logicalOr()
    {
        NodeP a = logicalAnd();
        while(error_.empty() && accept("||")) a = binary("||", std::move(a), logicalAnd());
        return a;
    }
    /** @brief Logical and: `&&`. */
    NodeP logicalAnd()
    {
        NodeP a = bitOr();
        while(error_.empty() && accept("&&")) a = binary("&&", std::move(a), bitOr());
        return a;
    }
    /** @brief Bitwise or: `|` and OR. */
    NodeP bitOr()
    {
        NodeP a = bitXor();
        while(error_.empty())
        {
            if(!peek("||") && accept("|")) a = binary("|", std::move(a), bitXor());
            else if(acceptWord("OR")) a = binary("|", std::move(a), bitXor());
            else break;
        }
        return a;
    }
    /** @brief Bitwise exclusive or: XOR. */
    NodeP bitXor()
    {
        NodeP a = bitAnd();
        while(error_.empty() && acceptWord("XOR")) a = binary("XOR", std::move(a), bitAnd());
        return a;
    }
    /** @brief Bitwise and: `&` and AND. */
    NodeP bitAnd()
    {
        NodeP a = equality();
        while(error_.empty())
        {
            if(!peek("&&") && accept("&")) a = binary("&", std::move(a), equality());
            else if(acceptWord("AND")) a = binary("&", std::move(a), equality());
            else break;
        }
        return a;
    }
    /** @brief Equality: `==`, `=`, `!=` and `#`. */
    NodeP equality()
    {
        NodeP a = relational();
        while(error_.empty())
        {
            if(accept("==") || (!peek("=<") && !peek("=>") && accept("="))) a = binary("==", std::move(a), relational());
            else if(accept("!=") || accept("#")) a = binary("!=", std::move(a), relational());
            else break;
        }
        return a;
    }
    /** @brief Comparisons: `<`, `<=`, `>`, `>=`. */
    NodeP relational()
    {
        NodeP a = shift();
        while(error_.empty())
        {
            if(accept("<=")) a = binary("<=", std::move(a), shift());
            else if(accept(">=")) a = binary(">=", std::move(a), shift());
            else if(!peek("<<") && accept("<")) a = binary("<", std::move(a), shift());
            else if(!peek(">>") && accept(">")) a = binary(">", std::move(a), shift());
            else break;
        }
        return a;
    }
    /** @brief Shifts: `<<`, `>>` (arithmetic) and `>>>` (logical). */
    NodeP shift()
    {
        NodeP a = additive();
        while(error_.empty())
        {
            if(accept(">>>")) a = binary(">>>", std::move(a), additive());
            else if(accept(">>")) a = binary(">>", std::move(a), additive());
            else if(accept("<<")) a = binary("<<", std::move(a), additive());
            else break;
        }
        return a;
    }
    /** @brief Addition and subtraction. */
    NodeP additive()
    {
        NodeP a = multiplicative();
        while(error_.empty())
        {
            if(accept("+")) a = binary("+", std::move(a), multiplicative());
            else if(accept("-")) a = binary("-", std::move(a), multiplicative());
            else break;
        }
        return a;
    }
    /** @brief Multiplication, division and modulo. */
    NodeP multiplicative()
    {
        NodeP a = power();
        while(error_.empty())
        {
            if(!peek("**") && accept("*")) a = binary("*", std::move(a), power());
            else if(accept("/")) a = binary("/", std::move(a), power());
            else if(accept("%")) a = binary("%", std::move(a), power());
            else break;
        }
        return a;
    }
    /** @brief Power: `**` or `^`, right-associative. */
    NodeP power()
    {
        NodeP a = unary();
        if(error_.empty() && (accept("**") || accept("^")))
            return binary("^", std::move(a), power());   // right-associative
        return a;
    }
    /** @brief Unary operators: `-`, `+`, `!` and `~`. */
    NodeP unary()
    {
        const char* ops[] = { "-", "+", "!", "~" };
        for(int i = 0; i < 4; ++i)
        {
            if(i == 2 && peek("!=")) continue;
            if(accept(ops[i]))
            {
                NodeP n(new CalcNode(N_UNARY));
                n->op = ops[i];
                n->kids.push_back(unary());
                return n;
            }
        }
        if(acceptWord("NOT"))
        {
            NodeP n(new CalcNode(N_UNARY));
            n->op = "!";
            n->kids.push_back(unary());
            return n;
        }
        return primary();
    }

    /**
     * @brief A number, a variable A..L, a constant (PI, D2R, R2D, VAL), RNDM, a
     *        function call (ABS, SQRT, MIN, MAX, ATAN2, ...) or a parenthesised
     *        expression.
     */
    NodeP primary()
    {
        skip();
        if(p_ >= s_.size()) { fail("unexpected end of expression"); return NodeP(); }
        const char c = s_[p_];
        if(c == '(')
        {
            ++p_;
            NodeP n = statements();
            if(!accept(")")) fail("expected ')'");
            return n;
        }
        if(std::isdigit(static_cast<unsigned char>(c)) || c == '.')
        {
            NodeP n(new CalcNode(N_NUM));
            char* end = 0;
            if(c == '0' && p_ + 1 < s_.size() && (s_[p_ + 1] == 'x' || s_[p_ + 1] == 'X'))
                n->number = static_cast<double>(std::strtoull(s_.c_str() + p_ + 2, &end, 16));
            else
                n->number = std::strtod(s_.c_str() + p_, &end);
            if(end == s_.c_str() + p_) { fail("bad number"); return NodeP(); }
            p_ = static_cast<std::size_t>(end - s_.c_str());
            return n;
        }
        if(std::isalpha(static_cast<unsigned char>(c)))
        {
            std::size_t q = p_;
            while(q < s_.size() && (std::isalnum(static_cast<unsigned char>(s_[q])) || s_[q] == '_')) ++q;
            std::string word = s_.substr(p_, q - p_);
            for(std::size_t i = 0; i < word.size(); ++i)
                word[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(word[i])));
            p_ = q;
            if(word.size() == 1 && word[0] >= 'A' && word[0] <= 'L')
            {
                NodeP n(new CalcNode(N_VAR));
                n->var = word[0] - 'A';
                return n;
            }
            if(word == "VAL") return NodeP(new CalcNode(N_VAL));
            if(word == "RNDM") return NodeP(new CalcNode(N_RNDM));
            if(word == "PI" || word == "D2R" || word == "R2D")
            {
                NodeP n(new CalcNode(N_NUM));
                n->number = word == "PI" ? kPi : (word == "D2R" ? kPi / 180.0 : 180.0 / kPi);
                return n;
            }
            static const char* const funcs[] = {
                "ABS", "SQR", "SQRT", "EXP", "LN", "LOG", "LOGE", "LOG10", "CEIL", "FLOOR",
                "NINT", "SIN", "COS", "TAN", "ASIN", "ACOS", "ATAN", "ATAN2", "SINH", "COSH",
                "TANH", "FMOD", "MIN", "MAX", "ISNAN", "ISINF", "FINITE" };
            bool known = false;
            for(std::size_t i = 0; i < sizeof funcs / sizeof funcs[0]; ++i)
                if(word == funcs[i]) known = true;
            if(!known) { fail("unknown name '" + word + "'"); return NodeP(); }
            if(!accept("(")) { fail("expected '(' after " + word); return NodeP(); }
            NodeP n(new CalcNode(N_CALL));
            n->op = word;
            n->kids.push_back(ternary());
            while(error_.empty() && accept(","))
                n->kids.push_back(ternary());
            if(!accept(")")) { fail("expected ')'"); return NodeP(); }
            const std::size_t argc = n->kids.size();
            const bool variadic = word == "MIN" || word == "MAX" || word == "ISNAN" ||
                                  word == "ISINF" || word == "FINITE";
            const std::size_t want = (word == "ATAN2" || word == "FMOD") ? 2 : 1;
            if(variadic ? argc < 1 : argc != want)
                fail("wrong number of arguments to " + word);
            return n;
        }
        fail("unexpected '" + std::string(1, c) + "'");
        return NodeP();
    }
};

/**
 * @brief Evaluate the tree: `args` holds A..L, `val` the record's VAL.
 *
 * Logic operators give 1 or 0; bitwise operators work on 32-bit integers, as in
 * EPICS.
 */
double eval(const CalcNode& n, double* args, double val)
{
    switch(n.kind)
    {
    case N_NUM:  return n.number;
    case N_VAR:  return args[n.var];
    case N_VAL:  return val;
    case N_RNDM: return static_cast<double>(std::rand()) / RAND_MAX;
    case N_ASSIGN:
        args[n.var] = eval(*n.kids[0], args, val);
        return args[n.var];
    case N_SEQ:
    {
        double r = 0;
        for(std::size_t i = 0; i < n.kids.size(); ++i)
            r = eval(*n.kids[i], args, val);
        return r;
    }
    case N_TERNARY:
        return eval(*n.kids[0], args, val) != 0.0 ? eval(*n.kids[1], args, val)
                                                  : eval(*n.kids[2], args, val);
    case N_UNARY:
    {
        const double a = eval(*n.kids[0], args, val);
        if(n.op == "-") return -a;
        if(n.op == "+") return a;
        if(n.op == "!") return a == 0.0 ? 1.0 : 0.0;
        return static_cast<double>(static_cast<int32_t>(~toBits(a)));   // ~
    }
    case N_BINARY:
    {
        if(n.op == "&&")
            return (eval(*n.kids[0], args, val) != 0.0 && eval(*n.kids[1], args, val) != 0.0) ? 1.0 : 0.0;
        if(n.op == "||")
            return (eval(*n.kids[0], args, val) != 0.0 || eval(*n.kids[1], args, val) != 0.0) ? 1.0 : 0.0;
        const double a = eval(*n.kids[0], args, val), b = eval(*n.kids[1], args, val);
        const std::string& o = n.op;
        if(o == "+") return a + b;
        if(o == "-") return a - b;
        if(o == "*") return a * b;
        if(o == "/") return a / b;
        if(o == "^") return std::pow(a, b);
        if(o == "%")
        {
            const int32_t d = toInt(b);
            return d == 0 ? NAN : static_cast<double>(toInt(a) % d);
        }
        if(o == "<")  return a < b ? 1.0 : 0.0;
        if(o == "<=") return a <= b ? 1.0 : 0.0;
        if(o == ">")  return a > b ? 1.0 : 0.0;
        if(o == ">=") return a >= b ? 1.0 : 0.0;
        if(o == "==") return a == b ? 1.0 : 0.0;
        if(o == "!=") return a != b ? 1.0 : 0.0;
        const uint32_t x = toBits(a), y = toBits(b);
        if(o == "&")   return static_cast<double>(static_cast<int32_t>(x & y));
        if(o == "|")   return static_cast<double>(static_cast<int32_t>(x | y));
        if(o == "XOR") return static_cast<double>(static_cast<int32_t>(x ^ y));
        const unsigned sh = static_cast<unsigned>(toInt(b)) & 31u;
        if(o == "<<")  return static_cast<double>(static_cast<int32_t>(x << sh));
        if(o == ">>")  return static_cast<double>(static_cast<int32_t>(x) >> sh);
        if(o == ">>>") return static_cast<double>(x >> sh);
        return NAN;
    }
    case N_CALL:
    {
        const std::string& f = n.op;
        if(f == "MIN" || f == "MAX")
        {
            double r = eval(*n.kids[0], args, val);
            for(std::size_t i = 1; i < n.kids.size(); ++i)
            {
                const double v = eval(*n.kids[i], args, val);
                if(std::isnan(v) || std::isnan(r)) r = NAN;
                else r = (f == "MIN") ? (v < r ? v : r) : (v > r ? v : r);
            }
            return r;
        }
        if(f == "ISNAN" || f == "ISINF" || f == "FINITE")
        {
            bool any = false, all = true;
            for(std::size_t i = 0; i < n.kids.size(); ++i)
            {
                const double v = eval(*n.kids[i], args, val);
                if(f == "ISNAN" && std::isnan(v)) any = true;
                if(f == "ISINF" && std::isinf(v)) any = true;
                if(!std::isfinite(v)) all = false;
            }
            return (f == "FINITE" ? all : any) ? 1.0 : 0.0;
        }
        const double a = eval(*n.kids[0], args, val);
        if(f == "ATAN2") return std::atan2(a, eval(*n.kids[1], args, val));
        if(f == "FMOD")  return std::fmod(a, eval(*n.kids[1], args, val));
        if(f == "ABS")   return std::fabs(a);
        if(f == "SQR")   return a * a;
        if(f == "SQRT")  return std::sqrt(a);
        if(f == "EXP")   return std::exp(a);
        if(f == "LN" || f == "LOGE") return std::log(a);
        if(f == "LOG" || f == "LOG10") return std::log10(a);
        if(f == "CEIL")  return std::ceil(a);
        if(f == "FLOOR") return std::floor(a);
        if(f == "NINT")  return a >= 0 ? std::floor(a + 0.5) : std::ceil(a - 0.5);
        if(f == "SIN")   return std::sin(a);
        if(f == "COS")   return std::cos(a);
        if(f == "TAN")   return std::tan(a);
        if(f == "ASIN")  return std::asin(a);
        if(f == "ACOS")  return std::acos(a);
        if(f == "ATAN")  return std::atan(a);
        if(f == "SINH")  return std::sinh(a);
        if(f == "COSH")  return std::cosh(a);
        if(f == "TANH")  return std::tanh(a);
        return NAN;
    }
    }
    return NAN;
}

} // namespace

/** @brief Not compiled yet. */
CalcExpression::CalcExpression() : root_(), ok_(false) {}
/** @brief Frees the tree. */
CalcExpression::~CalcExpression() {}

/**
 * @brief Compile an expression into a tree; an empty expression is the constant
 *        0. A syntax error is returned in error.
 */
bool CalcExpression::compile(const std::string& text, std::string& error)
{
    error.clear();
    ok_ = false;
    std::string t = text;
    if(t.find_first_not_of(" \t") == std::string::npos)
    {
        root_.reset(new CalcNode(N_NUM));
        ok_ = true;
        return true;
    }
    Parser parser(t);
    root_ = parser.parse(error);
    ok_ = root_ != nullptr && error.empty();
    return ok_;
}

double CalcExpression::evaluate(double* args, double val) const
{
    return ok_ ? eval(*root_, args, val) : NAN;
}

bool calcEvaluate(const std::string& text, double* args, double val, double& result,
                  std::string& error)
{
    CalcExpression e;
    if(!e.compile(text, error))
        return false;
    result = e.evaluate(args, val);
    return true;
}

} // namespace paras
