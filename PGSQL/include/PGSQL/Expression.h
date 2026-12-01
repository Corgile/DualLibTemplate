#pragma once

#include <PGSQL/detail/Text.h>

#include <cstdint>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace PGSQL
{
    struct Expr;
    struct Query;
    struct Target;
    struct OrderItem;

    // A statement parameter value: literals render as $n and the raw value
    // lands here with its type preserved (null/bool/int/double/string).
    using PgValue = std::variant<std::nullptr_t, bool, std::int64_t, double, std::string>;

    namespace detail
    {
        struct WindowDef;
        struct ExprNode;
        struct QueryNode;

        // A bare string in a value position means a column reference.
        Expr ToExpr(const Expr& expr);
        Expr ToExpr(const char* column);
        Expr ToExpr(const std::string& column);

        // value [NOT] IN (item, ...)
        Expr MakeInList(Expr value, std::vector<Expr> items, bool negated);
    }

    // Lightweight handle to an immutable expression node. Value semantics:
    // copying is cheap, nodes are never modified after construction.
    // Numeric literals convert implicitly, so Col("age") > 18 works.
    struct Expr
    {
        std::shared_ptr<const detail::ExprNode> Node;

        Expr() noexcept = default;

        Expr(std::shared_ptr<const detail::ExprNode> node) noexcept
            : Node(std::move(node))
        {
        }

        Expr(std::int64_t value);
        Expr(int value);
        Expr(double value);

        bool IsEmpty() const noexcept
        {
            return Node == nullptr;
        }

        // SELECT-target alias: Col("name").As("n").
        Target As(std::string alias) const;

        // ORDER BY items: Col("name").Asc().NullsLast().
        OrderItem Asc() const;
        OrderItem Desc() const;
        OrderItem Using(std::string op) const;
        OrderItem NullsFirst() const;
        OrderItem NullsLast() const;

        // ---- Predicates on this expression ----
        // Column-first SQL wording: Col("age").Between(18, 30),
        // Col("name").Like("A%"), Col("id").In(1, 2, 3).
        Expr Between(Expr low, Expr high) const;
        Expr NotBetween(Expr low, Expr high) const;

        // String overloads bind the argument as a value parameter.
        Expr Like(Expr pattern) const;
        Expr Like(std::string pattern) const;
        Expr NotLike(Expr pattern) const;
        Expr NotLike(std::string pattern) const;
        Expr ILike(Expr pattern) const;
        Expr ILike(std::string pattern) const;
        Expr NotILike(Expr pattern) const;
        Expr NotILike(std::string pattern) const;
        Expr SimilarTo(Expr pattern) const;
        Expr SimilarTo(std::string pattern) const;
        Expr NotSimilarTo(Expr pattern) const;
        Expr NotSimilarTo(std::string pattern) const;

        // IN (item, ...) / NOT IN (item, ...); numbers and bare strings convert.
        template <typename... Exprs>
            requires(sizeof...(Exprs) > 0)
        Expr In(Exprs... items) const
        {
            return detail::MakeInList(*this, {detail::ToExpr(std::move(items))...}, false);
        }

        template <typename... Exprs>
            requires(sizeof...(Exprs) > 0)
        Expr NotIn(Exprs... items) const
        {
            return detail::MakeInList(*this, {detail::ToExpr(std::move(items))...}, true);
        }

        // IN (subquery) / NOT IN (subquery); defined in Query.h.
        Expr In(const Query& subquery) const;
        Expr NotIn(const Query& subquery) const;

        // IS [NOT] TRUE / FALSE / UNKNOWN, IS [NOT] NULL.
        Expr IsNull() const;
        Expr IsNotNull() const;
        Expr IsTrue() const;
        Expr IsNotTrue() const;
        Expr IsFalse() const;
        Expr IsNotFalse() const;
        Expr IsUnknown() const;
        Expr IsNotUnknown() const;

        // Null-safe comparisons: x IS [NOT] DISTINCT FROM y.
        Expr IsDistinctFrom(Expr other) const;
        Expr IsNotDistinctFrom(Expr other) const;

        // Aggregate FILTER: Sum(x).Filter(cond) -> sum(x) FILTER (WHERE cond).
        Expr Filter(Expr condition) const;

        // Window call: Sum(x).Over("w") or Sum(x).Over(WindowDef{}...).
        Expr Over(std::string windowName) const;
        Expr Over(detail::WindowDef def) const;

        // Array subscript: arr[index].
        Expr operator[](Expr index) const;

        // x::type
        Expr Cast(std::string type) const;
    };

    // ---- WINDOW frame ----

    enum class FrameBoundKind
    {
        UnboundedPreceding, // UNBOUNDED PRECEDING          - window starts at the first partition row
        Preceding,          // <n> PRECEDING                - n rows/units before the current row
        CurrentRow,         // CURRENT ROW                  - the current row itself
        Following,          // <n> FOLLOWING                - n rows/units after the current row
        UnboundedFollowing, // UNBOUNDED FOLLOWING          - window ends at the last partition row
    };

    struct FrameBound
    {
        FrameBoundKind Kind = FrameBoundKind::CurrentRow;
        std::uint64_t Offset = 0;
    };

    inline constexpr FrameBound UnboundedPreceding{FrameBoundKind::UnboundedPreceding, 0};
    inline constexpr FrameBound CurrentRowBound{FrameBoundKind::CurrentRow, 0};
    inline constexpr FrameBound UnboundedFollowing{FrameBoundKind::UnboundedFollowing, 0};

    inline FrameBound Preceding(std::uint64_t offset)
    {
        return FrameBound{FrameBoundKind::Preceding, offset};
    }

    inline FrameBound Following(std::uint64_t offset)
    {
        return FrameBound{FrameBoundKind::Following, offset};
    }

    enum class FrameMode
    {
        Rows,   // ROWS:   physical rows, e.g. ROWS BETWEEN 3 PRECEDING AND CURRENT ROW
        Range,  // RANGE:  peer rows by ORDER BY value distance
        Groups, // GROUPS: peer groups of the ORDER BY value
    };

    enum class FrameExclusion
    {
        None,       // default frame behavior (no EXCLUDE clause)
        CurrentRow, // EXCLUDE CURRENT ROW: drop the current row from the frame
        Group,      // EXCLUDE GROUP:      drop the current row's whole peer group
        Ties,       // EXCLUDE TIES:       keep the current row, drop its peers
        NoOthers,   // EXCLUDE NO OTHERS:  explicit form of the default
    };

    struct FrameClause
    {
        FrameMode Mode = FrameMode::Rows;
        FrameBound Start;
        FrameBound End;
        bool IsBetween = false;
        FrameExclusion Exclusion = FrameExclusion::None;

        FrameClause ExcludeCurrentRow() const
        {
            FrameClause copy = *this;
            copy.Exclusion = FrameExclusion::CurrentRow;
            return copy;
        }

        FrameClause ExcludeGroup() const
        {
            FrameClause copy = *this;
            copy.Exclusion = FrameExclusion::Group;
            return copy;
        }

        FrameClause ExcludeTies() const
        {
            FrameClause copy = *this;
            copy.Exclusion = FrameExclusion::Ties;
            return copy;
        }

        FrameClause ExcludeNoOthers() const
        {
            FrameClause copy = *this;
            copy.Exclusion = FrameExclusion::NoOthers;
            return copy;
        }
    };

    inline FrameClause RowsBetween(FrameBound start, FrameBound end)
    {
        FrameClause frame;
        frame.Mode = FrameMode::Rows;
        frame.Start = start;
        frame.End = end;
        frame.IsBetween = true;
        return frame;
    }

    inline FrameClause RangeBetween(FrameBound start, FrameBound end)
    {
        FrameClause frame;
        frame.Mode = FrameMode::Range;
        frame.Start = start;
        frame.End = end;
        frame.IsBetween = true;
        return frame;
    }

    inline FrameClause GroupsBetween(FrameBound start, FrameBound end)
    {
        FrameClause frame;
        frame.Mode = FrameMode::Groups;
        frame.Start = start;
        frame.End = end;
        frame.IsBetween = true;
        return frame;
    }

    inline FrameClause Rows(FrameBound start)
    {
        FrameClause frame;
        frame.Mode = FrameMode::Rows;
        frame.Start = start;
        return frame;
    }

    inline FrameClause Range(FrameBound start)
    {
        FrameClause frame;
        frame.Mode = FrameMode::Range;
        frame.Start = start;
        return frame;
    }

    inline FrameClause Groups(FrameBound start)
    {
        FrameClause frame;
        frame.Mode = FrameMode::Groups;
        frame.Start = start;
        return frame;
    }

    namespace detail
    {
        enum class ExprKind
        {
            Literal,   // Value bound as $n; FlagA = inline keyword. Int(18) -> $1, Null() -> NULL
            Column,    // Segments = dotted parts, last may be "*".      Col({"a","b"}) -> a.b
            Param,     // manual placeholder, Text = "$n".               Param(1) -> $1
            Star,      // "*" select target.                             Star() -> *
            Func,      // Text=name, Children=args; FlagA=DISTINCT, FlagB=star, Extra=FILTER cond
            Cast,      // Children[0] :: Text.                           Col("x").Cast("int") -> x::int
            Unary,     // Text=operator on Children[0]; FlagA=postfix.   -x, x IS NULL
            Binary,    // Children[0..1], Text=operator.                 a + b, a = b, a IS DISTINCT FROM b
            Nary,      // Children joined by Text ("AND"/"OR").          a AND b AND c
            Between,   // Children[0]=value, [1]=low, [2]=high; FlagA=NOT
            InList,    // Children[0]=value, rest=items; FlagA=NOT, FlagB=subquery operand
            Like,      // Children[0..1], Text=operator; FlagA=NOT.      n LIKE 'A%', n SIMILAR TO 'a%'
            Over,      // Children[0] OVER window; FlagA=inline Window, else name in Text
            Filter,    // Children[0] FILTER (WHERE Extra).              sum(x) FILTER (WHERE p)
            AnyAll,    // ANY/ALL (Children[0]); FlagA=ALL.              x = ANY (SELECT ...)
            Exists,    // EXISTS Children[0](a Sub).                     EXISTS (SELECT ...)
            CaseExpr,  // Children[0]=operand?, rest=WHEN/THEN pairs; Extra=ELSE
            Row,       // (Children, ...)                                Row(1, 2) -> ($1, $2)
            Array,     // ARRAY[Children...]                             Array(1, 2) -> ARRAY[$1, $2]
            Subscript, // Children[0][ Children[1] ].                    arr[1] -> arr[$1]
            Sub,       // (subquery), shared QueryNode.                  Sub(q) -> (SELECT ...)
            Raw,       // Text rendered verbatim.                        Raw("row_number() OVER w")
        };

        // Higher number = weaker binding. An operand is parenthesized when
        // its precedence is greater-or-equal to the context threshold.
        enum class Precedence
        {
            Atom = 0, // literals, columns, calls:    18, a.b, count(x) - never parenthesized
            Cast,     // x::type                      - binds tighter than unary
            Unary,    // -x, +x                       - one operand, high precedence
            Mul,      // *, /, %                      - a * b + c parses as (a*b) + c
            Add,      // +, -, ||                     - a + b * c parses as a + (b*c)
            Compare,  // =, <>, <, <=, >, >=, IS [NOT] DISTINCT FROM - non-associative
            IsTest,   // IS NULL, BETWEEN, IN, LIKE   - a = b IS NULL needs no parens
            Not,      // NOT                          - NOT a = b parses as NOT (a = b)
            And,      // AND                          - a AND b OR c parses as (a AND b) OR c
            Or,       // OR                           - weakest binding
        };

        // ---- Window definitions ----

        // A named window's definition: WindowDef{}.Partition("d").Order(x.Asc())
        // .Frame(RowsBetween(UnboundedPreceding, CurrentRowBound)).
        struct WindowDef
        {
            std::vector<Expr> PartitionBy;
            std::vector<OrderItem> OrderBy;
            FrameClause FrameSpec;
            bool HasFrame = false;

            template <typename... Exprs>
            WindowDef Partition(Exprs... exprs) const
            {
                WindowDef copy = *this;
                copy.PartitionBy = {detail::ToExpr(std::move(exprs))...};
                return copy;
            }

            template <typename... Items>
            WindowDef Order(Items... items) const
            {
                WindowDef copy = *this;
                copy.OrderBy = {OrderItem(items)...};
                return copy;
            }

            WindowDef Frame(FrameClause frame) const
            {
                WindowDef copy = *this;
                copy.FrameSpec = frame;
                copy.HasFrame = true;
                return copy;
            }
        };

        struct ExprNode
        {
            ExprKind Kind = ExprKind::Literal;
            int Prec = 0;
            std::string Text;
            PgValue Value;
            std::vector<std::string> Segments;
            std::vector<Expr> Children;
            Expr Extra;
            struct WindowDef Window;
            std::shared_ptr<const QueryNode> Sub;
            bool FlagA = false;
            bool FlagB = false;
        };

        inline std::shared_ptr<ExprNode> NewNode(ExprKind kind, Precedence prec)
        {
            auto node = std::make_shared<ExprNode>();
            node->Kind = kind;
            node->Prec = static_cast<int>(prec);
            return node;
        }

        inline Expr WrapNode(std::shared_ptr<ExprNode> node)
        {
            return Expr{std::move(node)};
        }

        inline Expr MakeBinary(Expr left, std::string op, Expr right, Precedence prec)
        {
            auto node = NewNode(ExprKind::Binary, prec);
            node->Text = std::move(op);
            node->Children = {std::move(left), std::move(right)};
            return WrapNode(std::move(node));
        }

        inline Expr MakeUnary(Expr operand, std::string op, Precedence prec, bool postfix)
        {
            auto node = NewNode(ExprKind::Unary, prec);
            node->Text = std::move(op);
            node->Children = {std::move(operand)};
            node->FlagA = postfix;
            return WrapNode(std::move(node));
        }

        // value [NOT] IN (item, ...)
        inline Expr MakeInList(Expr value, std::vector<Expr> items, bool negated)
        {
            auto node = NewNode(ExprKind::InList, Precedence::IsTest);
            node->Children.insert(node->Children.end(), std::move(value));
            node->Children.insert(node->Children.end(), items.begin(), items.end());
            node->FlagA = negated;
            return WrapNode(std::move(node));
        }

        // IN (subquery): the subquery expression is the single operand.
        inline Expr MakeInSubquery(Expr value, Expr subquery, bool negated)
        {
            auto node = NewNode(ExprKind::InList, Precedence::IsTest);
            node->Children = {std::move(value), std::move(subquery)};
            node->FlagA = negated;
            node->FlagB = true;
            return WrapNode(std::move(node));
        }

        // EXISTS/ANY/ALL style wrapper around a subquery.
        inline Expr MakeWrapped(ExprKind kind, Expr child, Precedence prec, bool flag)
        {
            auto node = NewNode(kind, prec);
            node->Children = {std::move(child)};
            node->FlagA = flag;
            return WrapNode(std::move(node));
        }
    }

    inline Expr Int(std::int64_t value)
    {
        auto node = detail::NewNode(detail::ExprKind::Literal, detail::Precedence::Atom);
        node->Value = value;
        return detail::WrapNode(std::move(node));
    }

    inline Expr Num(double value)
    {
        auto node = detail::NewNode(detail::ExprKind::Literal, detail::Precedence::Atom);
        node->Value = value;
        return detail::WrapNode(std::move(node));
    }

    inline Expr::Expr(std::int64_t value)
        : Expr(Int(value))
    {
    }

    inline Expr::Expr(int value)
        : Expr(Int(value))
    {
    }

    inline Expr::Expr(double value)
        : Expr(Num(value))
    {
    }

    // String value. Rendered as a $n placeholder; the raw value is collected
    // into the statement parameter list (no quoting, no injection surface).
    inline Expr Str(const std::string& value)
    {
        auto node = detail::NewNode(detail::ExprKind::Literal, detail::Precedence::Atom);
        node->Value = value;
        return detail::WrapNode(std::move(node));
    }

    inline Expr Str(const char* value)
    {
        return Str(std::string(value));
    }

    inline Expr Bool(bool value)
    {
        auto node = detail::NewNode(detail::ExprKind::Literal, detail::Precedence::Atom);
        node->Value = value;
        return detail::WrapNode(std::move(node));
    }

    // NULL is a keyword, not a value: rendered inline, never parameterized.
    inline Expr Null()
    {
        auto node = detail::NewNode(detail::ExprKind::Literal, detail::Precedence::Atom);
        node->Value = nullptr;
        node->FlagA = true;
        return detail::WrapNode(std::move(node));
    }

    inline Expr Param(int index)
    {
        auto node = detail::NewNode(detail::ExprKind::Param, detail::Precedence::Atom);
        node->Text = "$" + std::to_string(index);
        return detail::WrapNode(std::move(node));
    }

    // Raw SQL fragment, rendered verbatim wherever it appears.
    inline Expr Raw(std::string sql)
    {
        auto node = detail::NewNode(detail::ExprKind::Raw, detail::Precedence::Atom);
        node->Text = std::move(sql);
        return detail::WrapNode(std::move(node));
    }

    inline Expr Star()
    {
        return detail::WrapNode(detail::NewNode(detail::ExprKind::Star, detail::Precedence::Atom));
    }

    inline Expr Col(std::vector<std::string> segments)
    {
        auto node = detail::NewNode(detail::ExprKind::Column, detail::Precedence::Atom);
        node->Segments = std::move(segments);
        return detail::WrapNode(std::move(node));
    }

    inline Expr Col(std::initializer_list<std::string> segments)
    {
        return Col(std::vector<std::string>(segments));
    }

    inline Expr Col(const std::string& dotted)
    {
        std::vector<std::string> segments;
        std::size_t start = 0;
        while (true)
        {
            const std::size_t dot = dotted.find('.', start);
            segments.push_back(dotted.substr(start, dot == std::string::npos ? dot : dot - start));
            if (dot == std::string::npos)
            {
                break;
            }
            start = dot + 1;
        }
        return Col(std::move(segments));
    }

    inline Expr Col(const char* dotted)
    {
        return Col(std::string(dotted));
    }

    // ---- SELECT target list ----

    struct Target
    {
        Expr Expression;
        std::string Alias;

        Target(const Expr& expr)
            : Expression(expr)
        {
        }

        // A bare string target is a column: Select("id", "name").
        Target(const char* column)
            : Expression(Col(std::string(column)))
        {
        }

        Target(const std::string& column)
            : Expression(Col(column))
        {
        }

        Target As(std::string alias) const
        {
            Target copy = *this;
            copy.Alias = std::move(alias);
            return copy;
        }
    };

    inline Target Expr::As(std::string alias) const
    {
        return Target(*this).As(std::move(alias));
    }

    // ---- ORDER BY ----

    enum class OrderDirection
    {
        Default, // no direction keyword:          ORDER BY a
        Asc,     // ORDER BY a ASC                 - smallest first (explicit default)
        Desc,    // ORDER BY a DESC                - largest first
        Using,   // ORDER BY a USING >             - explicit operator, for custom types
    };

    enum class NullsOrder
    {
        Default, // engine default (NULLS LAST for ASC, FIRST for DESC)
        First,   // NULLS FIRST                    - nulls sort before all values
        Last,    // NULLS LAST                     - nulls sort after all values
    };

    struct OrderItem
    {
        Expr Expression;
        OrderDirection Direction = OrderDirection::Default;
        NullsOrder Nulls = NullsOrder::Default;
        std::string UsingOperator;

        OrderItem(const Expr& expr)
            : Expression(expr)
        {
        }

        // A bare string sorts by that column: OrderBy("name").
        OrderItem(const char* column)
            : Expression(Col(std::string(column)))
        {
        }

        OrderItem(const std::string& column)
            : Expression(Col(column))
        {
        }

        OrderItem Asc() const
        {
            OrderItem copy = *this;
            copy.Direction = OrderDirection::Asc;
            return copy;
        }

        OrderItem Desc() const
        {
            OrderItem copy = *this;
            copy.Direction = OrderDirection::Desc;
            return copy;
        }

        OrderItem Using(std::string op) const
        {
            OrderItem copy = *this;
            copy.Direction = OrderDirection::Using;
            copy.UsingOperator = std::move(op);
            return copy;
        }

        OrderItem NullsFirst() const
        {
            OrderItem copy = *this;
            copy.Nulls = NullsOrder::First;
            return copy;
        }

        OrderItem NullsLast() const
        {
            OrderItem copy = *this;
            copy.Nulls = NullsOrder::Last;
            return copy;
        }
    };

    inline OrderItem Expr::Asc() const
    {
        return OrderItem(*this).Asc();
    }

    inline OrderItem Expr::Desc() const
    {
        return OrderItem(*this).Desc();
    }

    inline OrderItem Expr::Using(std::string op) const
    {
        return OrderItem(*this).Using(std::move(op));
    }

    inline OrderItem Expr::NullsFirst() const
    {
        return OrderItem(*this).NullsFirst();
    }

    inline OrderItem Expr::NullsLast() const
    {
        return OrderItem(*this).NullsLast();
    }


    struct FuncOptions
    {
        bool Distinct = false;
        bool Star = false;
        Expr Filter; // FILTER (WHERE ...) condition, empty = no FILTER clause
    };

    inline Expr Func(std::string name, std::vector<Expr> args, FuncOptions options = {})
    {
        auto node = detail::NewNode(detail::ExprKind::Func, detail::Precedence::Atom);
        node->Text = std::move(name);
        node->Children = std::move(args);
        node->FlagA = options.Distinct;
        node->FlagB = options.Star;
        node->Extra = std::move(options.Filter);
        return detail::WrapNode(std::move(node));
    }

    // Zero-argument call: Func("now").
    inline Expr Func(std::string name)
    {
        return Func(std::move(name), {});
    }

    // Common aggregates.
    inline Expr Count(Expr arg, FuncOptions options = {})
    {
        return Func("count", {std::move(arg)}, std::move(options));
    }

    inline Expr CountStar()
    {
        FuncOptions options;
        options.Star = true;
        return Func("count", {}, options);
    }

    inline Expr Sum(Expr arg, FuncOptions options = {})
    {
        return Func("sum", {std::move(arg)}, std::move(options));
    }

    inline Expr Avg(Expr arg, FuncOptions options = {})
    {
        return Func("avg", {std::move(arg)}, std::move(options));
    }

    inline Expr Min(Expr arg, FuncOptions options = {})
    {
        return Func("min", {std::move(arg)}, std::move(options));
    }

    inline Expr Max(Expr arg, FuncOptions options = {})
    {
        return Func("max", {std::move(arg)}, std::move(options));
    }

    // ---- Common SQL functions ----
    //
    // Frequently used functions are provided as named callables that render
    // the lowercase SQL name; anything not listed can be called through the
    // "name"_func literal. Arguments convert as elsewhere: numbers
    // implicitly, bare strings become columns (use Col/_col for clarity).
    // Parameters whose SQL meaning is a string literal (format fields,
    // delimiters) have a const char* overload that binds a value parameter.

    namespace detail
    {
        template <typename... Args>
        Expr Fn(const char* name, Args... args)
        {
            return Func(name, {ToExpr(std::move(args))...});
        }
    }

    // -- Conditional --

    template <typename... Args>
    Expr Coalesce(Args... args)
    {
        return detail::Fn("coalesce", std::move(args)...);
    }

    template <typename A, typename B>
    Expr Nullif(A a, B b)
    {
        return detail::Fn("nullif", std::move(a), std::move(b));
    }

    template <typename... Args>
    Expr Greatest(Args... args)
    {
        return detail::Fn("greatest", std::move(args)...);
    }

    template <typename... Args>
    Expr Least(Args... args)
    {
        return detail::Fn("least", std::move(args)...);
    }

    // -- String --

    template <typename A>
    Expr Upper(A a)
    {
        return detail::Fn("upper", std::move(a));
    }

    template <typename A>
    Expr Lower(A a)
    {
        return detail::Fn("lower", std::move(a));
    }

    template <typename A>
    Expr Length(A a)
    {
        return detail::Fn("length", std::move(a));
    }

    template <typename A, typename B, typename C>
    Expr Substring(A a, B from, C count)
    {
        return detail::Fn("substring", std::move(a), std::move(from), std::move(count));
    }

    template <typename A>
    Expr Trim(A a)
    {
        return detail::Fn("trim", std::move(a));
    }

    template <typename A, typename B>
    Expr Replace(A a, Expr from, Expr to)
    {
        return detail::Fn("replace", std::move(a), std::move(from), std::move(to));
    }

    // from/to are string values in the SQL sense: Replace(x, "a", "b").
    template <typename A>
    Expr Replace(A a, const char* from, const char* to)
    {
        return detail::Fn("replace", std::move(a), Str(from), Str(to));
    }

    template <typename A, typename B>
    Expr SplitPart(A a, Expr delimiter, B index)
    {
        return detail::Fn("split_part", std::move(a), std::move(delimiter), std::move(index));
    }

    template <typename A, typename B>
    Expr SplitPart(A a, const char* delimiter, B index)
    {
        return detail::Fn("split_part", std::move(a), Str(delimiter), std::move(index));
    }

    template <typename A>
    Expr StartsWith(A a, Expr prefix)
    {
        return detail::Fn("starts_with", std::move(a), std::move(prefix));
    }

    template <typename A>
    Expr StartsWith(A a, const char* prefix)
    {
        return detail::Fn("starts_with", std::move(a), Str(prefix));
    }

    template <typename A, typename B>
    Expr Lpad(A a, B length)
    {
        return detail::Fn("lpad", std::move(a), std::move(length));
    }

    template <typename A, typename B>
    Expr Lpad(A a, B length, Expr fill)
    {
        return detail::Fn("lpad", std::move(a), std::move(length), std::move(fill));
    }

    template <typename A, typename B>
    Expr Lpad(A a, B length, const char* fill)
    {
        return detail::Fn("lpad", std::move(a), std::move(length), Str(fill));
    }

    template <typename A, typename B>
    Expr Rpad(A a, B length)
    {
        return detail::Fn("rpad", std::move(a), std::move(length));
    }

    template <typename A, typename B>
    Expr Rpad(A a, B length, Expr fill)
    {
        return detail::Fn("rpad", std::move(a), std::move(length), std::move(fill));
    }

    template <typename A, typename B>
    Expr Rpad(A a, B length, const char* fill)
    {
        return detail::Fn("rpad", std::move(a), std::move(length), Str(fill));
    }

    template <typename A, typename B>
    Expr Repeat(A a, B count)
    {
        return detail::Fn("repeat", std::move(a), std::move(count));
    }

    // concat_ws(separator, value, ...)
    template <typename Sep, typename... Args>
    Expr ConcatWs(Sep separator, Args... args)
    {
        return detail::Fn("concat_ws", std::move(separator), std::move(args)...);
    }

    // -- Math --

    template <typename A>
    Expr Abs(A a)
    {
        return detail::Fn("abs", std::move(a));
    }

    template <typename A>
    Expr Round(A a)
    {
        return detail::Fn("round", std::move(a));
    }

    template <typename A, typename B>
    Expr Round(A a, B digits)
    {
        return detail::Fn("round", std::move(a), std::move(digits));
    }

    template <typename A, typename B>
    Expr Power(A a, B b)
    {
        return detail::Fn("power", std::move(a), std::move(b));
    }

    template <typename A>
    Expr Sqrt(A a)
    {
        return detail::Fn("sqrt", std::move(a));
    }

    template <typename A, typename B>
    Expr Mod(A a, B b)
    {
        return detail::Fn("mod", std::move(a), std::move(b));
    }

    template <typename A>
    Expr Floor(A a)
    {
        return detail::Fn("floor", std::move(a));
    }

    template <typename A>
    Expr Ceil(A a)
    {
        return detail::Fn("ceil", std::move(a));
    }

    template <typename A>
    Expr Exp(A a)
    {
        return detail::Fn("exp", std::move(a));
    }

    template <typename A>
    Expr Ln(A a)
    {
        return detail::Fn("ln", std::move(a));
    }

    template <typename A>
    Expr Log(A a)
    {
        return detail::Fn("log", std::move(a));
    }

    inline Expr Random()
    {
        return Func("random", {});
    }

    // -- Date/time --

    inline Expr Now()
    {
        return Func("now", {});
    }

    template <typename A>
    Expr Age(A a)
    {
        return detail::Fn("age", std::move(a));
    }

    template <typename A, typename B>
    Expr Age(A a, B b)
    {
        return detail::Fn("age", std::move(a), std::move(b));
    }

    // date_trunc('day', source): the field is a string value by meaning.
    template <typename B>
    Expr DateTrunc(const char* field, B source)
    {
        return detail::Fn("date_trunc", Str(field), std::move(source));
    }

    template <typename B>
    Expr DateTrunc(Expr field, B source)
    {
        return detail::Fn("date_trunc", std::move(field), std::move(source));
    }

    // date_part('year', source)
    template <typename B>
    Expr DatePart(const char* field, B source)
    {
        return detail::Fn("date_part", Str(field), std::move(source));
    }

    template <typename B>
    Expr DatePart(Expr field, B source)
    {
        return detail::Fn("date_part", std::move(field), std::move(source));
    }

    // to_char(value, 'YYYY-MM-DD'): the format is a string value.
    template <typename A>
    Expr ToChar(A a, const char* format)
    {
        return detail::Fn("to_char", std::move(a), Str(format));
    }

    template <typename A>
    Expr ToChar(A a, Expr format)
    {
        return detail::Fn("to_char", std::move(a), std::move(format));
    }

    template <typename A>
    Expr ToDate(A a)
    {
        return detail::Fn("to_date", std::move(a));
    }

    template <typename A>
    Expr ToTimestamp(A a)
    {
        return detail::Fn("to_timestamp", std::move(a));
    }

    template <typename A>
    Expr ToNumber(A a)
    {
        return detail::Fn("to_number", std::move(a));
    }

    // -- Aggregates beyond the five above --

    template <typename A>
    Expr StringAgg(A a, Expr delimiter, FuncOptions options = {})
    {
        return Func("string_agg", {detail::ToExpr(std::move(a)), std::move(delimiter)},
                    std::move(options));
    }

    template <typename A>
    Expr StringAgg(A a, const char* delimiter, FuncOptions options = {})
    {
        return Func("string_agg", {detail::ToExpr(std::move(a)), Str(delimiter)},
                    std::move(options));
    }

    template <typename A>
    Expr ArrayAgg(A a, FuncOptions options = {})
    {
        return Func("array_agg", {detail::ToExpr(std::move(a))}, std::move(options));
    }

    template <typename A>
    Expr BoolAnd(A a, FuncOptions options = {})
    {
        return Func("bool_and", {detail::ToExpr(std::move(a))}, std::move(options));
    }

    template <typename A>
    Expr BoolOr(A a, FuncOptions options = {})
    {
        return Func("bool_or", {detail::ToExpr(std::move(a))}, std::move(options));
    }

    template <typename A>
    Expr Every(A a, FuncOptions options = {})
    {
        return Func("every", {detail::ToExpr(std::move(a))}, std::move(options));
    }

    // -- Array --

    template <typename A>
    Expr Cardinality(A a)
    {
        return detail::Fn("cardinality", std::move(a));
    }

    // x::type
    inline Expr Expr::Cast(std::string type) const
    {
        auto node = detail::NewNode(detail::ExprKind::Cast, detail::Precedence::Cast);
        node->Text = std::move(type);
        node->Children = {*this};
        return detail::WrapNode(std::move(node));
    }

    inline Expr Not(Expr operand)
    {
        return detail::MakeUnary(std::move(operand), "NOT", detail::Precedence::Not, false);
    }

    inline Expr Expr::IsNull() const
    {
        return detail::MakeUnary(*this, "IS NULL", detail::Precedence::IsTest, true);
    }

    inline Expr Expr::IsNotNull() const
    {
        return detail::MakeUnary(*this, "IS NOT NULL", detail::Precedence::IsTest, true);
    }

    inline Expr Expr::IsTrue() const
    {
        return detail::MakeUnary(*this, "IS TRUE", detail::Precedence::IsTest, true);
    }

    inline Expr Expr::IsNotTrue() const
    {
        return detail::MakeUnary(*this, "IS NOT TRUE", detail::Precedence::IsTest, true);
    }

    inline Expr Expr::IsFalse() const
    {
        return detail::MakeUnary(*this, "IS FALSE", detail::Precedence::IsTest, true);
    }

    inline Expr Expr::IsNotFalse() const
    {
        return detail::MakeUnary(*this, "IS NOT FALSE", detail::Precedence::IsTest, true);
    }

    inline Expr Expr::IsUnknown() const
    {
        return detail::MakeUnary(*this, "IS UNKNOWN", detail::Precedence::IsTest, true);
    }

    inline Expr Expr::IsNotUnknown() const
    {
        return detail::MakeUnary(*this, "IS NOT UNKNOWN", detail::Precedence::IsTest, true);
    }

    // Generic comparison-level binary operator (non-associative).
    inline Expr BinaryOp(Expr left, std::string op, Expr right)
    {
        return detail::MakeBinary(std::move(left), std::move(op), std::move(right), detail::Precedence::Compare);
    }

    // String concatenation ("||", additive precedence).
    inline Expr Concat(Expr left, Expr right)
    {
        return detail::MakeBinary(std::move(left), "||", std::move(right), detail::Precedence::Add);
    }

    inline Expr Concat(const char* left, Expr right)
    {
        return Concat(Col(std::string(left)), std::move(right));
    }

    namespace detail
    {
        inline Expr MakeNary(std::vector<Expr> children, std::string op, Precedence prec)
        {
            auto node = NewNode(ExprKind::Nary, prec);
            node->Text = std::move(op);
            node->Children = std::move(children);
            return WrapNode(std::move(node));
        }
    }

    inline Expr And(std::vector<Expr> conditions)
    {
        if (conditions.empty())
        {
            return Expr{};
        }
        if (conditions.size() == 1)
        {
            return std::move(conditions.front());
        }
        return detail::MakeNary(std::move(conditions), "AND", detail::Precedence::And);
    }

    inline Expr Or(std::vector<Expr> conditions)
    {
        if (conditions.empty())
        {
            return Expr{};
        }
        if (conditions.size() == 1)
        {
            return std::move(conditions.front());
        }
        return detail::MakeNary(std::move(conditions), "OR", detail::Precedence::Or);
    }

    namespace detail
    {
        // Appends one operand to a n-ary node, flattening same-level n-aries.
        inline Expr AppendNary(Expr base, Expr operand, const char* op, Precedence prec)
        {
            if (base.IsEmpty())
            {
                return operand;
            }
            if (operand.IsEmpty())
            {
                return base;
            }
            if (base.Node->Kind == ExprKind::Nary && base.Node->Prec == static_cast<int>(prec))
            {
                std::vector<Expr> children = base.Node->Children;
                children.push_back(std::move(operand));
                return MakeNary(std::move(children), op, prec);
            }
            return MakeNary({std::move(base), std::move(operand)}, op, prec);
        }
    }

    inline Expr Expr::Between(Expr low, Expr high) const
    {
        auto node = detail::NewNode(detail::ExprKind::Between, detail::Precedence::IsTest);
        node->Children = {*this, std::move(low), std::move(high)};
        return detail::WrapNode(std::move(node));
    }

    inline Expr Expr::NotBetween(Expr low, Expr high) const
    {
        auto node = detail::NewNode(detail::ExprKind::Between, detail::Precedence::IsTest);
        node->Children = {*this, std::move(low), std::move(high)};
        node->FlagA = true;
        return detail::WrapNode(std::move(node));
    }

    namespace detail
    {
        inline Expr MakeLike(Expr left, const char* op, Expr right, bool negated)
        {
            auto node = NewNode(ExprKind::Like, Precedence::IsTest);
            node->Text = op;
            node->Children = {std::move(left), std::move(right)};
            node->FlagA = negated;
            return WrapNode(std::move(node));
        }
    }

    inline Expr Expr::Like(Expr pattern) const
    {
        return detail::MakeLike(*this, "LIKE", std::move(pattern), false);
    }

    inline Expr Expr::Like(std::string pattern) const
    {
        return Like(Str(std::move(pattern)));
    }

    inline Expr Expr::NotLike(Expr pattern) const
    {
        return detail::MakeLike(*this, "LIKE", std::move(pattern), true);
    }

    inline Expr Expr::NotLike(std::string pattern) const
    {
        return NotLike(Str(std::move(pattern)));
    }

    inline Expr Expr::ILike(Expr pattern) const
    {
        return detail::MakeLike(*this, "ILIKE", std::move(pattern), false);
    }

    inline Expr Expr::ILike(std::string pattern) const
    {
        return ILike(Str(std::move(pattern)));
    }

    inline Expr Expr::NotILike(Expr pattern) const
    {
        return detail::MakeLike(*this, "ILIKE", std::move(pattern), true);
    }

    inline Expr Expr::NotILike(std::string pattern) const
    {
        return NotILike(Str(std::move(pattern)));
    }

    inline Expr Expr::SimilarTo(Expr pattern) const
    {
        return detail::MakeLike(*this, "SIMILAR TO", std::move(pattern), false);
    }

    inline Expr Expr::SimilarTo(std::string pattern) const
    {
        return SimilarTo(Str(std::move(pattern)));
    }

    inline Expr Expr::NotSimilarTo(Expr pattern) const
    {
        return detail::MakeLike(*this, "SIMILAR TO", std::move(pattern), true);
    }

    inline Expr Expr::NotSimilarTo(std::string pattern) const
    {
        return NotSimilarTo(Str(std::move(pattern)));
    }

    inline Expr Expr::IsDistinctFrom(Expr other) const
    {
        return BinaryOp(*this, "IS DISTINCT FROM", std::move(other));
    }

    inline Expr Expr::IsNotDistinctFrom(Expr other) const
    {
        return BinaryOp(*this, "IS NOT DISTINCT FROM", std::move(other));
    }

    inline Expr Expr::Filter(Expr condition) const
    {
        auto node = detail::NewNode(detail::ExprKind::Filter, detail::Precedence::Atom);
        node->Children = {*this};
        node->Extra = std::move(condition);
        return detail::WrapNode(std::move(node));
    }

    inline Expr Expr::Over(std::string windowName) const
    {
        auto node = detail::NewNode(detail::ExprKind::Over, detail::Precedence::Atom);
        node->Children = {*this};
        node->Text = std::move(windowName);
        return detail::WrapNode(std::move(node));
    }

    inline Expr Expr::Over(detail::WindowDef def) const
    {
        auto node = detail::NewNode(detail::ExprKind::Over, detail::Precedence::Atom);
        node->Children = {*this};
        node->Window = std::move(def);
        node->FlagA = true;
        return detail::WrapNode(std::move(node));
    }

    inline Expr Expr::operator[](Expr index) const
    {
        auto node = detail::NewNode(detail::ExprKind::Subscript, detail::Precedence::Cast);
        node->Children = {*this, std::move(index)};
        return detail::WrapNode(std::move(node));
    }

    // ---- CASE / ROW / ARRAY ----

    // CASE [operand] WHEN c THEN r ... [ELSE e] END, built fluently:
    // Case().When(c1, r1).When(c2, r2).Else(d).End().
    struct CaseBuilder
    {
        Expr Operand;
        std::vector<Expr> Pairs;
        Expr ElseResult;

        CaseBuilder& When(Expr condition, Expr result)
        {
            Pairs.push_back(std::move(condition));
            Pairs.push_back(std::move(result));
            return *this;
        }

        CaseBuilder& Else(Expr result)
        {
            ElseResult = std::move(result);
            return *this;
        }

        Expr End() const
        {
            auto node = detail::NewNode(detail::ExprKind::CaseExpr, detail::Precedence::Atom);
            if (!Operand.IsEmpty())
            {
                node->Children.push_back(Operand);
            }
            node->Children.insert(node->Children.end(), Pairs.begin(), Pairs.end());
            node->Extra = ElseResult;
            return detail::WrapNode(std::move(node));
        }
    };

    inline CaseBuilder Case()
    {
        return CaseBuilder{};
    }

    inline CaseBuilder Case(Expr operand)
    {
        CaseBuilder builder;
        builder.Operand = std::move(operand);
        return builder;
    }

    // (a, b, ...) - a row constructor for row comparisons.
    inline Expr Row(std::vector<Expr> items)
    {
        auto node = detail::NewNode(detail::ExprKind::Row, detail::Precedence::Atom);
        node->Children = std::move(items);
        return detail::WrapNode(std::move(node));
    }

    // ARRAY[a, b, ...]
    inline Expr Array(std::vector<Expr> items)
    {
        auto node = detail::NewNode(detail::ExprKind::Array, detail::Precedence::Atom);
        node->Children = std::move(items);
        return detail::WrapNode(std::move(node));
    }

    // ANY/ALL quantified comparisons; the Query overloads are in Query.h:
    // x = AnyOf(SELECT ...), x < AllOf(array). (Not named Any/All because
    // the Select(All, ...) tag variable already occupies "All".)
    inline Expr AnyOf(Expr operand)
    {
        return detail::MakeWrapped(detail::ExprKind::AnyAll, std::move(operand), detail::Precedence::Atom,
                                   false);
    }

    inline Expr AllOf(Expr operand)
    {
        return detail::MakeWrapped(detail::ExprKind::AnyAll, std::move(operand), detail::Precedence::Atom,
                                   true);
    }

    inline Expr operator==(Expr left, Expr right)
    {
        return BinaryOp(std::move(left), "=", std::move(right));
    }

    inline Expr operator!=(Expr left, Expr right)
    {
        return BinaryOp(std::move(left), "<>", std::move(right));
    }

    inline Expr operator<(Expr left, Expr right)
    {
        return BinaryOp(std::move(left), "<", std::move(right));
    }

    inline Expr operator<=(Expr left, Expr right)
    {
        return BinaryOp(std::move(left), "<=", std::move(right));
    }

    inline Expr operator>(Expr left, Expr right)
    {
        return BinaryOp(std::move(left), ">", std::move(right));
    }

    inline Expr operator>=(Expr left, Expr right)
    {
        return BinaryOp(std::move(left), ">=", std::move(right));
    }

    inline Expr operator+(Expr left, Expr right)
    {
        return detail::MakeBinary(std::move(left), "+", std::move(right), detail::Precedence::Add);
    }

    inline Expr operator-(Expr left, Expr right)
    {
        return detail::MakeBinary(std::move(left), "-", std::move(right), detail::Precedence::Add);
    }

    inline Expr operator*(Expr left, Expr right)
    {
        return detail::MakeBinary(std::move(left), "*", std::move(right), detail::Precedence::Mul);
    }

    inline Expr operator/(Expr left, Expr right)
    {
        return detail::MakeBinary(std::move(left), "/", std::move(right), detail::Precedence::Mul);
    }

    inline Expr operator%(Expr left, Expr right)
    {
        return detail::MakeBinary(std::move(left), "%", std::move(right), detail::Precedence::Mul);
    }

    inline Expr operator-(Expr operand)
    {
        return detail::MakeUnary(std::move(operand), "-", detail::Precedence::Unary, false);
    }

    inline Expr operator+(Expr operand)
    {
        return detail::MakeUnary(std::move(operand), "+", detail::Precedence::Unary, false);
    }

    inline Expr operator!(Expr operand)
    {
        return Not(std::move(operand));
    }

    inline Expr operator&&(Expr left, Expr right)
    {
        return detail::AppendNary(std::move(left), std::move(right), "AND", detail::Precedence::And);
    }

    inline Expr operator||(Expr left, Expr right)
    {
        return detail::AppendNary(std::move(left), std::move(right), "OR", detail::Precedence::Or);
    }

    // ---- String-literal column shorthand ----
    //
    // In operand position a string literal is a column reference, never a
    // string value; a string value must be explicit (Str("x") or "x"_str)
    // because Expr has no string constructor - that is what keeps 'O'Reilly'
    // from being rendered as an identifier. Operators themselves cannot take
    // a string lhs (C++ only considers user-defined operators when at least
    // one operand has class type), so operator forms use "age"_col > 18.
    namespace detail
    {
        inline Expr ToExpr(const Expr& expr)
        {
            return expr;
        }

        // A bare string in a value position means a column reference.
        inline Expr ToExpr(const char* column)
        {
            return Col(std::string(column));
        }

        inline Expr ToExpr(const std::string& column)
        {
            return Col(column);
        }
    }

    // A function name bound to a callable: "nullif"_func(a, b) renders
    // nullif(a, b). Aggregate modifiers chain before the call:
    // "sum"_func.Distinct()(x), "count"_func.Filter(cond)(x).
    struct FuncLiteral
    {
        std::string Name;
        FuncOptions Options;

        // Zero or more arguments; bare strings are columns, numbers convert.
        template <typename... Args>
        Expr operator()(Args... args) const
        {
            return Func(Name, {detail::ToExpr(std::move(args))...}, Options);
        }

        FuncLiteral Distinct() const
        {
            FuncLiteral copy = *this;
            copy.Options.Distinct = true;
            return copy;
        }

        FuncLiteral Star() const
        {
            FuncLiteral copy = *this;
            copy.Options.Star = true;
            return copy;
        }

        FuncLiteral Filter(Expr condition) const
        {
            FuncLiteral copy = *this;
            copy.Options.Filter = std::move(condition);
            return copy;
        }
    };

    // User-defined literals for the two explicit forms: "name"_col is a
    // column reference, "O'Reilly"_str is a string value.
    namespace Literals
    {
        inline Expr operator""_col(const char* text, std::size_t length)
        {
            return Col(std::string(text, length));
        }

        inline Expr operator""_str(const char* text, std::size_t length)
        {
            return Str(std::string(text, length));
        }

        // "nullif"_func(a, b) - a callable bound to that function name.
        inline FuncLiteral operator""_func(const char* text, std::size_t length)
        {
            return FuncLiteral{std::string(text, length), {}};
        }
    }
}
