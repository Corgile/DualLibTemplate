#pragma once

#include <PGSQL/Export.h>
#include <PGSQL/Expression.h>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace PGSQL
{
    struct Query;
    struct SqlText;

    namespace detail
    {
        struct QueryNode;
    }

    // ---- GROUP BY ----

    namespace detail
    {
        enum class GroupingKind
        {
            Empty,  // ()
            Single, // expr
            List,   // (expr, ...)
            Rollup, // ROLLUP(expr, ...)
            Cube,   // CUBE(expr, ...)
            Sets,   // GROUPING SETS(grouping, ...)
        };

        struct GroupingData
        {
            GroupingKind Kind = GroupingKind::Single;
            std::vector<Expr> Elements;
            std::vector<GroupingData> Sets;
        };
    }

    // A GROUP BY element. Plain expressions convert implicitly (single
    // grouping); a bare string is that column; Rollup/Cube/GroupingSets
    // produce the special forms.
    struct Grouping
    {
        detail::GroupingData Data;

        Grouping(Expr expr)
        {
            Data.Kind = detail::GroupingKind::Single;
            Data.Elements = {std::move(expr)};
        }

        Grouping(const char* column)
            : Grouping(Col(std::string(column)))
        {
        }
    };

    inline Grouping EmptyGrouping()
    {
        Grouping g = Grouping(Expr{});
        g.Data.Kind = detail::GroupingKind::Empty;
        g.Data.Elements.clear();
        return g;
    }

    // (expr, ...) as one grouping element.
    inline Grouping GroupedList(std::vector<Expr> exprs)
    {
        Grouping g = Grouping(Expr{});
        g.Data.Kind = detail::GroupingKind::List;
        g.Data.Elements = std::move(exprs);
        return g;
    }

    inline Grouping Rollup(std::vector<Expr> exprs)
    {
        Grouping g = Grouping(Expr{});
        g.Data.Kind = detail::GroupingKind::Rollup;
        g.Data.Elements = std::move(exprs);
        return g;
    }

    inline Grouping Cube(std::vector<Expr> exprs)
    {
        Grouping g = Grouping(Expr{});
        g.Data.Kind = detail::GroupingKind::Cube;
        g.Data.Elements = std::move(exprs);
        return g;
    }

    inline Grouping GroupingSets(std::vector<Grouping> sets)
    {
        Grouping g = Grouping(Expr{});
        g.Data.Kind = detail::GroupingKind::Sets;
        g.Data.Sets.reserve(sets.size());
        for (Grouping& set : sets)
        {
            g.Data.Sets.push_back(std::move(set.Data));
        }
        return g;
    }

    // ---- FROM items ----

    struct ColumnDef
    {
        std::string Name;
        std::string Type;
    };

    inline ColumnDef ColDef(std::string name, std::string type)
    {
        return ColumnDef{std::move(name), std::move(type)};
    }

    namespace detail
    {
        enum class TableRefKind
        {
            Table,    // Name [ONLY] [*] [TABLESAMPLE ...]
            Sub,      // [LATERAL] (query)
            Func,     // function call, optionally WITH ORDINALITY / column defs
            RowsFrom, // ROWS FROM (...)
            Join,     // Left join Right
        };

        enum class JoinType
        {
            Inner,        // INNER JOIN / plain JOIN:      a JOIN b ON ...
            Left,         // LEFT [OUTER] JOIN:            keep unmatched left rows
            Right,        // RIGHT [OUTER] JOIN:           keep unmatched right rows
            Full,         // FULL [OUTER] JOIN:            keep unmatched rows of both sides
            Cross,        // CROSS JOIN:                   cartesian product, no condition
            Natural,      // NATURAL JOIN:                 join on all same-named columns
            NaturalLeft,  // NATURAL LEFT [OUTER] JOIN
            NaturalRight, // NATURAL RIGHT [OUTER] JOIN
            NaturalFull,  // NATURAL FULL [OUTER] JOIN
        };

        enum class JoinCondition
        {
            None,  // no condition keyword: used by CROSS / NATURAL joins
            On,    // ON expression:                  a JOIN b ON a.x = b.y
            Using, // USING (column, ...):            a JOIN b USING (id)
        };

        struct TableRefData
        {
            TableRefKind Kind = TableRefKind::Table;

            // Table
            std::string Name;
            bool Only = false;
            bool InheritStar = false;

            // TABLESAMPLE (Table kind)
            bool HasSample = false;
            std::string SampleMethod;
            std::vector<Expr> SampleArgs;
            bool HasSeed = false;
            Expr Seed;

            // Sub
            bool Lateral = false;
            std::shared_ptr<const QueryNode> Sub;

            // Func
            std::vector<Expr> FuncArgs;
            bool WithOrdinality = false;
            bool HasColumnDefs = false;
            std::vector<ColumnDef> ColumnDefs;

            // RowsFrom
            std::vector<TableRefData> RowsFromItems;

            // Join
            JoinType Join = JoinType::Inner;
            JoinCondition Condition = JoinCondition::None;
            std::shared_ptr<TableRefData> Left;
            std::shared_ptr<TableRefData> Right;
            Expr OnExpression;
            std::vector<std::string> UsingColumns;
            std::string UsingAlias;

            // Alias (all kinds)
            std::string Alias;
            std::vector<std::string> ColumnAliases;
        };
    }

    struct JoinBuilder;

    struct TableRef
    {
        detail::TableRefData D;

        TableRef() = default;

        // Implicit so From("users") and a.Join("b") read like SQL.
        TableRef(const char* name)
        {
            D.Kind = detail::TableRefKind::Table;
            D.Name = name;
        }

        TableRef(std::string name)
        {
            D.Kind = detail::TableRefKind::Table;
            D.Name = std::move(name);
        }

        // Wraps a prepared node (join results, unconditional joins).
        explicit TableRef(detail::TableRefData data)
            : D(std::move(data))
        {
        }

        TableRef Only() const
        {
            TableRef copy = *this;
            copy.D.Only = true;
            return copy;
        }

        // Renders the trailing "*" (include descendant tables).
        TableRef InheritStar() const
        {
            TableRef copy = *this;
            copy.D.InheritStar = true;
            return copy;
        }

        TableRef TableSample(std::string method, std::vector<Expr> args = {}) const
        {
            TableRef copy = *this;
            copy.D.HasSample = true;
            copy.D.SampleMethod = std::move(method);
            copy.D.SampleArgs = std::move(args);
            return copy;
        }

        TableRef Repeatable(Expr seed) const
        {
            TableRef copy = *this;
            copy.D.HasSeed = true;
            copy.D.Seed = std::move(seed);
            return copy;
        }

        TableRef Lateral() const
        {
            TableRef copy = *this;
            copy.D.Lateral = true;
            return copy;
        }

        TableRef WithOrdinality() const
        {
            TableRef copy = *this;
            copy.D.WithOrdinality = true;
            return copy;
        }

        TableRef As(std::string alias) const
        {
            TableRef copy = *this;
            copy.D.Alias = std::move(alias);
            return copy;
        }

        TableRef As(std::string alias, std::vector<std::string> columnAliases) const
        {
            TableRef copy = *this;
            copy.D.Alias = std::move(alias);
            copy.D.ColumnAliases = std::move(columnAliases);
            return copy;
        }

        TableRef ColumnDefs(std::vector<ColumnDef> defs) const
        {
            TableRef copy = *this;
            copy.D.HasColumnDefs = true;
            copy.D.ColumnDefs = std::move(defs);
            return copy;
        }

        // Column qualified by this table's alias (or name): users["id"].
        Expr operator[](const char* column) const;
        Expr operator[](const std::string& column) const;

        // Conditional joins: must be finished with .On(...) or .Using(...).
        JoinBuilder Join(TableRef right) const;
        JoinBuilder LeftJoin(TableRef right) const;
        JoinBuilder RightJoin(TableRef right) const;
        JoinBuilder FullJoin(TableRef right) const;

        // Unconditional joins, ready to use.
        TableRef CrossJoin(TableRef right) const;
        TableRef NaturalJoin(TableRef right) const;
        TableRef NaturalLeftJoin(TableRef right) const;
        TableRef NaturalRightJoin(TableRef right) const;
        TableRef NaturalFullJoin(TableRef right) const;
    };

    inline TableRef Table(std::string name)
    {
        TableRef ref;
        ref.D.Kind = detail::TableRefKind::Table;
        ref.D.Name = std::move(name);
        return ref;
    }

    // Defined after Query below.
    inline TableRef SubQuery(const Query& query);

    inline TableRef FuncRef(std::string name, std::vector<Expr> args = {})
    {
        TableRef ref;
        ref.D.Kind = detail::TableRefKind::Func;
        ref.D.Name = std::move(name);
        ref.D.FuncArgs = std::move(args);
        return ref;
    }

    inline TableRef RowsFrom(std::vector<TableRef> items)
    {
        TableRef ref;
        ref.D.Kind = detail::TableRefKind::RowsFrom;
        ref.D.RowsFromItems.reserve(items.size());
        for (TableRef& item : items)
        {
            ref.D.RowsFromItems.push_back(std::move(item.D));
        }
        return ref;
    }

    // Intermediate join: pick ON or USING to finish.
    struct JoinBuilder
    {
        detail::TableRefData D;

        TableRef On(Expr condition) const
        {
            JoinBuilder copy = *this;
            copy.D.Condition = detail::JoinCondition::On;
            copy.D.OnExpression = std::move(condition);
            return TableRef{std::move(copy.D)};
        }

        template <typename... Columns>
        TableRef Using(Columns... columns) const
        {
            JoinBuilder copy = *this;
            copy.D.Condition = detail::JoinCondition::Using;
            copy.D.UsingColumns = {std::move(columns)...};
            return TableRef{std::move(copy.D)};
        }

        // USING (...) AS join_using_alias
        template <typename... Columns>
        TableRef UsingAs(std::string alias, Columns... columns) const
        {
            JoinBuilder copy = *this;
            copy.D.Condition = detail::JoinCondition::Using;
            copy.D.UsingColumns = {std::move(columns)...};
            copy.D.UsingAlias = std::move(alias);
            return TableRef{std::move(copy.D)};
        }
    };

    namespace detail
    {
        inline JoinBuilder MakeJoin(const TableRef& left, TableRef right, JoinType type)
        {
            JoinBuilder builder;
            builder.D.Kind = TableRefKind::Join;
            builder.D.Join = type;
            builder.D.Left = std::make_shared<TableRefData>(left.D);
            builder.D.Right = std::make_shared<TableRefData>(std::move(right.D));
            return builder;
        }

        inline TableRef MakeUnconditionalJoin(const TableRef& left, TableRef right, JoinType type)
        {
            return TableRef{MakeJoin(left, std::move(right), type).D};
        }

        // users["id"] -> qualified column, using the alias when present.
        inline Expr QualifiedCol(const TableRefData& ref, std::string column)
        {
            std::string qualifier = !ref.Alias.empty() ? ref.Alias : ref.Name;
            if (qualifier.empty())
            {
                return Col(std::move(column));
            }
            std::vector<std::string> segments;
            std::size_t start = 0;
            while (true)
            {
                const std::size_t dot = qualifier.find('.', start);
                segments.push_back(qualifier.substr(start, dot == std::string::npos ? dot : dot - start));
                if (dot == std::string::npos)
                {
                    break;
                }
                start = dot + 1;
            }
            segments.push_back(std::move(column));
            return Col(std::move(segments));
        }
    }

    inline Expr TableRef::operator[](const char* column) const
    {
        return detail::QualifiedCol(D, column);
    }

    inline Expr TableRef::operator[](const std::string& column) const
    {
        return detail::QualifiedCol(D, column);
    }

    inline JoinBuilder TableRef::Join(TableRef right) const
    {
        return detail::MakeJoin(*this, std::move(right), detail::JoinType::Inner);
    }

    inline JoinBuilder TableRef::LeftJoin(TableRef right) const
    {
        return detail::MakeJoin(*this, std::move(right), detail::JoinType::Left);
    }

    inline JoinBuilder TableRef::RightJoin(TableRef right) const
    {
        return detail::MakeJoin(*this, std::move(right), detail::JoinType::Right);
    }

    inline JoinBuilder TableRef::FullJoin(TableRef right) const
    {
        return detail::MakeJoin(*this, std::move(right), detail::JoinType::Full);
    }

    inline TableRef TableRef::CrossJoin(TableRef right) const
    {
        return detail::MakeUnconditionalJoin(*this, std::move(right), detail::JoinType::Cross);
    }

    inline TableRef TableRef::NaturalJoin(TableRef right) const
    {
        return detail::MakeUnconditionalJoin(*this, std::move(right), detail::JoinType::Natural);
    }

    inline TableRef TableRef::NaturalLeftJoin(TableRef right) const
    {
        return detail::MakeUnconditionalJoin(*this, std::move(right), detail::JoinType::NaturalLeft);
    }

    inline TableRef TableRef::NaturalRightJoin(TableRef right) const
    {
        return detail::MakeUnconditionalJoin(*this, std::move(right), detail::JoinType::NaturalRight);
    }

    inline TableRef TableRef::NaturalFullJoin(TableRef right) const
    {
        return detail::MakeUnconditionalJoin(*this, std::move(right), detail::JoinType::NaturalFull);
    }

    // ---- FETCH ----

    struct FetchClause
    {
        bool Next = false; // FIRST vs NEXT
        bool HasCount = false;
        std::uint64_t Count = 0;
        bool Ties = false;        // WITH TIES vs ONLY
        bool SingularRow = false; // ROW vs ROWS
    };

    // ---- WITH ----

    enum class CteMaterialization
    {
        Default,         // no keyword:                        the planner decides
        Materialized,    // MATERIALIZED:                      compute once, cache the result
        NotMaterialized, // NOT MATERIALIZED:                  inline like a view
    };

    enum class CteSearchKind
    {
        None,         // no SEARCH clause: plain (non-recursive or unordered) CTE
        BreadthFirst, // SEARCH BREADTH FIRST BY cols SET col - visit parents before children
        DepthFirst,   // SEARCH DEPTH FIRST BY cols SET col  - visit children before siblings
    };

    struct CommonTableExpr
    {
        std::string Name;
        std::vector<std::string> Columns;
        std::shared_ptr<const detail::QueryNode> Statement;
        CteMaterialization Materialization = CteMaterialization::Default;

        // SEARCH ... SET column
        CteSearchKind Search = CteSearchKind::None;
        std::vector<std::string> SearchColumns;
        std::string SearchSetColumn;

        // CYCLE ... SET mark TO v DEFAULT v USING path
        bool HasCycle = false;
        std::vector<std::string> CycleColumns;
        std::string CycleMarkColumn;
        Expr CycleMarkValue;
        Expr CycleDefaultValue;
        std::string CyclePathColumn;

        CommonTableExpr(std::string name, const Query& statement);

        CommonTableExpr(std::string name, std::vector<std::string> columns, const Query& statement);

        CommonTableExpr Materialized() const
        {
            CommonTableExpr copy = *this;
            copy.Materialization = CteMaterialization::Materialized;
            return copy;
        }

        CommonTableExpr NotMaterialized() const
        {
            CommonTableExpr copy = *this;
            copy.Materialization = CteMaterialization::NotMaterialized;
            return copy;
        }

        // SEARCH BREADTH FIRST BY columns... SET setColumn
        template <typename... Columns>
        CommonTableExpr SearchBreadthFirstBy(std::string setColumn, Columns... columns) const
        {
            CommonTableExpr copy = *this;
            copy.Search = CteSearchKind::BreadthFirst;
            copy.SearchColumns = {std::move(columns)...};
            copy.SearchSetColumn = std::move(setColumn);
            return copy;
        }

        template <typename... Columns>
        CommonTableExpr SearchDepthFirstBy(std::string setColumn, Columns... columns) const
        {
            CommonTableExpr copy = *this;
            copy.Search = CteSearchKind::DepthFirst;
            copy.SearchColumns = {std::move(columns)...};
            copy.SearchSetColumn = std::move(setColumn);
            return copy;
        }

        // CYCLE columns SET markColumn TO markValue DEFAULT defaultValue USING pathColumn
        CommonTableExpr Cycle(std::vector<std::string> columns, std::string markColumn, Expr markValue,
                              Expr defaultValue, std::string pathColumn) const
        {
            CommonTableExpr copy = *this;
            copy.HasCycle = true;
            copy.CycleColumns = std::move(columns);
            copy.CycleMarkColumn = std::move(markColumn);
            copy.CycleMarkValue = std::move(markValue);
            copy.CycleDefaultValue = std::move(defaultValue);
            copy.CyclePathColumn = std::move(pathColumn);
            return copy;
        }
    };

    // ---- Immutable query node ----

    namespace detail
    {
        enum class DistinctMode
        {
            None,       // plain SELECT:               SELECT a, b
            All,        // SELECT ALL:                 keep duplicate rows (explicit default)
            Distinct,   // SELECT DISTINCT:            drop duplicate rows
            DistinctOn, // SELECT DISTINCT ON (expr, ...) - keep the first row per group
        };

        enum class CoreKind
        {
            Simple,   // SELECT ...                            - a full select core
            Table,    // TABLE name                            - shorthand for SELECT * FROM name
            Compound, // left SETOP right                      - UNION / INTERSECT / EXCEPT
        };

        enum class SetOp
        {
            Union,     // UNION:      rows of both queries, duplicates per Quantifier
            Intersect, // INTERSECT:  rows present in both queries
            Except,    // EXCEPT:     rows of the left query absent from the right
        };

        enum class Quantifier
        {
            None,     // bare keyword (defaults to DISTINCT semantics): UNION
            All,      // ALL:      keep duplicates -                UNION ALL
            Distinct, // DISTINCT: drop duplicates explicitly -     UNION DISTINCT
        };

        enum class GroupMode
        {
            Default,  // GROUP BY:                plain grouping
            All,      // GROUP BY ALL:            group, keeping duplicate input rows
            Distinct, // GROUP BY DISTINCT:       group on deduplicated input rows
        };

        enum class LockStrength
        {
            Update,      // FOR UPDATE:      exclusive row lock, the strongest
            NoKeyUpdate, // FOR NO KEY UPDATE - like UPDATE but key columns stay lock-free
            Share,       // FOR SHARE:       shared lock, blocks writers
            KeyShare,    // FOR KEY SHARE:   weakest lock, blocks only key changes
        };

        enum class LockWait
        {
            Default,    // no keyword:      wait until the locked rows are released
            NoWait,     // NOWAIT:          fail immediately on locked rows
            SkipLocked, // SKIP LOCKED:     skip rows another transaction holds
        };

        struct LockData
        {
            LockStrength Strength = LockStrength::Update;
            std::vector<std::string> Tables;
            LockWait Wait = LockWait::Default;
        };

        struct QueryNode
        {
            std::vector<CommonTableExpr> Ctes;
            bool Recursive = false;

            CoreKind Core = CoreKind::Simple;

            // Simple core
            DistinctMode Distinct = DistinctMode::None;
            std::vector<Expr> DistinctOnExprs;
            std::vector<Target> Targets;
            std::vector<TableRef> From;
            Expr Where;
            GroupMode GroupByMode = GroupMode::Default;
            std::vector<GroupingData> GroupBy;
            Expr Having;
            std::vector<std::pair<std::string, WindowDef>> Windows;

            // TABLE name core
            std::string TableName;
            bool TableOnly = false;
            bool TableStar = false;

            // Compound core
            SetOp Op = SetOp::Union;
            Quantifier Quant = Quantifier::None;
            std::shared_ptr<const QueryNode> Left;
            std::shared_ptr<const QueryNode> Right;

            // Tail
            std::vector<OrderItem> OrderBy;
            bool HasLimit = false;
            bool LimitAll = false;
            std::uint64_t LimitCount = 0;
            bool HasOffset = false;
            std::uint64_t OffsetCount = 0;
            bool HasFetch = false;
            FetchClause Fetch;
            std::vector<LockData> Locks;
        };

        inline void AppendLock(QueryNode& node, LockStrength strength)
        {
            LockData lock;
            lock.Strength = strength;
            node.Locks.push_back(std::move(lock));
        }

        inline void SetLockTables(QueryNode& node, std::vector<std::string> tables)
        {
            if (node.Locks.empty())
            {
                AppendLock(node, LockStrength::Update);
            }
            node.Locks.back().Tables = std::move(tables);
        }

        inline void SetLockWait(QueryNode& node, LockWait wait)
        {
            if (node.Locks.empty())
            {
                AppendLock(node, LockStrength::Update);
            }
            node.Locks.back().Wait = wait;
        }
    }

    // Immutable query value. All modifiers return a new Query sharing the
    // unchanged parts of the node tree (copy-on-write).
    struct Query
    {
        std::shared_ptr<const detail::QueryNode> Node;

        bool IsEmpty() const noexcept
        {
            return Node == nullptr;
        }

        Query OrderBy(std::vector<OrderItem> items) const;
        Query Limit(std::uint64_t count) const;
        Query LimitAll() const;
        Query Offset(std::uint64_t start) const;
        Query Fetch(FetchClause fetch) const;
        Query ForUpdate() const;
        Query ForNoKeyUpdate() const;
        Query ForShare() const;
        Query ForKeyShare() const;
        Query Of(std::vector<std::string> tables) const;
        Query NoWait() const;
        Query SkipLocked() const;

        Query Union(const Query& other) const;
        Query UnionAll(const Query& other) const;
        Query UnionDistinct(const Query& other) const;
        Query Intersect(const Query& other) const;
        Query IntersectAll(const Query& other) const;
        Query IntersectDistinct(const Query& other) const;
        Query Except(const Query& other) const;
        Query ExceptAll(const Query& other) const;
        Query ExceptDistinct(const Query& other) const;

        SqlText ToSql() const;
    };

    inline TableRef SubQuery(const Query& query)
    {
        TableRef ref;
        ref.D.Kind = detail::TableRefKind::Sub;
        ref.D.Sub = query.Node;
        return ref;
    }

    // A subquery as a parenthesized expression: Sub(q) -> (SELECT ...).
    inline Expr Sub(const Query& query)
    {
        auto node = detail::NewNode(detail::ExprKind::Sub, detail::Precedence::Atom);
        node->Sub = query.Node;
        return detail::WrapNode(std::move(node));
    }

    // EXISTS (SELECT ...)
    inline Expr Exists(const Query& query)
    {
        return detail::MakeWrapped(detail::ExprKind::Exists, Sub(query), detail::Precedence::Atom, false);
    }

    // ANY (SELECT ...) / ALL (SELECT ...)
    inline Expr AnyOf(const Query& query)
    {
        return detail::MakeWrapped(detail::ExprKind::AnyAll, Sub(query), detail::Precedence::Atom, false);
    }

    inline Expr AllOf(const Query& query)
    {
        return detail::MakeWrapped(detail::ExprKind::AnyAll, Sub(query), detail::Precedence::Atom, true);
    }

    inline Expr Expr::In(const Query& subquery) const
    {
        return detail::MakeInSubquery(*this, Sub(subquery), false);
    }

    inline Expr Expr::NotIn(const Query& subquery) const
    {
        return detail::MakeInSubquery(*this, Sub(subquery), true);
    }

    inline CommonTableExpr::CommonTableExpr(std::string name, const Query& statement)
        : Name(std::move(name))
          , Statement(statement.Node)
    {
    }

    inline CommonTableExpr::CommonTableExpr(std::string name, std::vector<std::string> columns, const Query& statement)
        : Name(std::move(name))
          , Columns(std::move(columns))
          , Statement(statement.Node)
    {
    }

    // ---- Staged builders ----
    //
    // Each clause returns the stage for that point in the PG grammar; the
    // methods of earlier clauses disappear from the returned stage, so clause
    // order is enforced at compile time. Stages are zero-cost wrappers: all
    // state lives in the shared QueryNode and methods copy it by value.

    namespace detail
    {
        Query Combine(const Query& left, const Query& right, SetOp op, Quantifier quant);
    }

    namespace detail
    {
        template <typename Stage, typename Change>
        Stage ChangedStage(const Stage& stage, Change&& change)
        {
            Stage copy = stage;
            change(copy.N);
            return copy;
        }

        template <typename... Targets>
        void AppendTargets(QueryNode& n, Targets... targets)
        {
            (n.Targets.push_back(Target(targets)), ...);
        }

        template <typename... Refs>
        void AppendFrom(QueryNode& n, Refs... refs)
        {
            (n.From.push_back(std::move(refs)), ...);
        }

        template <typename... Exprs>
        void AppendWhere(QueryNode& n, Exprs... exprs)
        {
            ((n.Where = AppendNary(n.Where, ToExpr(std::move(exprs)), "AND", Precedence::And)), ...);
        }

        template <typename... Groupings>
        void AppendGroupBy(QueryNode& n, GroupMode mode, Groupings... groupings)
        {
            n.GroupByMode = mode;
            (n.GroupBy.push_back(Grouping(groupings).Data), ...);
        }

        template <typename... Items>
        void AppendOrderBy(QueryNode& n, Items... items)
        {
            (n.OrderBy.push_back(OrderItem(items)), ...);
        }
    }

    // ORDER BY / LIMIT / OFFSET / FETCH / FOR UPDATE, plus set operations and
    // Build(). Every tail method stays in TailStage.
    struct TailStage
    {
        detail::QueryNode N;

        template <typename... Items>
        TailStage OrderBy(Items... items) const
        {
            return detail::ChangedStage(*this, [&](detail::QueryNode& n)
            {
                detail::AppendOrderBy(n, std::move(items)...);
            });
        }

        TailStage Limit(std::uint64_t count) const
        {
            return detail::ChangedStage(*this, [&](detail::QueryNode& n)
            {
                n.HasLimit = true;
                n.LimitAll = false;
                n.LimitCount = count;
            });
        }

        TailStage LimitAll() const
        {
            return detail::ChangedStage(*this, [&](detail::QueryNode& n)
            {
                n.HasLimit = true;
                n.LimitAll = true;
            });
        }

        TailStage Offset(std::uint64_t start) const
        {
            return detail::ChangedStage(*this, [&](detail::QueryNode& n)
            {
                n.HasOffset = true;
                n.OffsetCount = start;
            });
        }

        TailStage FetchFirst() const
        {
            return detail::ChangedStage(*this, [](detail::QueryNode& n)
            {
                n.HasFetch = true;
                n.Fetch = FetchClause{};
            });
        }

        TailStage FetchFirst(std::uint64_t count) const
        {
            return detail::ChangedStage(*this, [&](detail::QueryNode& n)
            {
                n.HasFetch = true;
                n.Fetch = FetchClause{};
                n.Fetch.HasCount = true;
                n.Fetch.Count = count;
            });
        }

        TailStage FetchNext() const
        {
            return detail::ChangedStage(*this, [](detail::QueryNode& n)
            {
                n.HasFetch = true;
                n.Fetch = FetchClause{};
                n.Fetch.Next = true;
            });
        }

        TailStage FetchNext(std::uint64_t count) const
        {
            return detail::ChangedStage(*this, [&](detail::QueryNode& n)
            {
                n.HasFetch = true;
                n.Fetch = FetchClause{};
                n.Fetch.Next = true;
                n.Fetch.HasCount = true;
                n.Fetch.Count = count;
            });
        }

        // Applies to the fetch clause set by FetchFirst/FetchNext.
        TailStage WithTies() const
        {
            return detail::ChangedStage(*this, [](detail::QueryNode& n) { n.Fetch.Ties = true; });
        }

        TailStage Row() const
        {
            return detail::ChangedStage(*this, [](detail::QueryNode& n) { n.Fetch.SingularRow = true; });
        }

        TailStage Rows() const
        {
            return detail::ChangedStage(*this, [](detail::QueryNode& n) { n.Fetch.SingularRow = false; });
        }

        TailStage ForUpdate() const
        {
            return detail::ChangedStage(*this, [](detail::QueryNode& n)
            {
                detail::AppendLock(n, detail::LockStrength::Update);
            });
        }

        TailStage ForNoKeyUpdate() const
        {
            return detail::ChangedStage(*this, [](detail::QueryNode& n)
            {
                detail::AppendLock(n, detail::LockStrength::NoKeyUpdate);
            });
        }

        TailStage ForShare() const
        {
            return detail::ChangedStage(*this, [](detail::QueryNode& n)
            {
                detail::AppendLock(n, detail::LockStrength::Share);
            });
        }

        TailStage ForKeyShare() const
        {
            return detail::ChangedStage(*this, [](detail::QueryNode& n)
            {
                detail::AppendLock(n, detail::LockStrength::KeyShare);
            });
        }

        // Applies to the most recently appended locking clause.
        template <typename... Tables>
        TailStage Of(Tables... tables) const
        {
            return detail::ChangedStage(*this, [&](detail::QueryNode& n)
            {
                detail::SetLockTables(n, {std::move(tables)...});
            });
        }

        TailStage NoWait() const
        {
            return detail::ChangedStage(*this, [](detail::QueryNode& n)
            {
                detail::SetLockWait(n, detail::LockWait::NoWait);
            });
        }

        TailStage SkipLocked() const
        {
            return detail::ChangedStage(*this, [](detail::QueryNode& n)
            {
                detail::SetLockWait(n, detail::LockWait::SkipLocked);
            });
        }

        Query Build() const
        {
            return Query{std::make_shared<const detail::QueryNode>(N)};
        }

        operator Query() const
        {
            return Build();
        }

        Query Union(const Query& other) const
        {
            return detail::Combine(Build(), other, detail::SetOp::Union, detail::Quantifier::None);
        }

        Query UnionAll(const Query& other) const
        {
            return detail::Combine(Build(), other, detail::SetOp::Union, detail::Quantifier::All);
        }

        Query UnionDistinct(const Query& other) const
        {
            return detail::Combine(Build(), other, detail::SetOp::Union, detail::Quantifier::Distinct);
        }

        Query Intersect(const Query& other) const
        {
            return detail::Combine(Build(), other, detail::SetOp::Intersect, detail::Quantifier::None);
        }

        Query IntersectAll(const Query& other) const
        {
            return detail::Combine(Build(), other, detail::SetOp::Intersect, detail::Quantifier::All);
        }

        Query IntersectDistinct(const Query& other) const
        {
            return detail::Combine(Build(), other, detail::SetOp::Intersect, detail::Quantifier::Distinct);
        }

        Query Except(const Query& other) const
        {
            return detail::Combine(Build(), other, detail::SetOp::Except, detail::Quantifier::None);
        }

        Query ExceptAll(const Query& other) const
        {
            return detail::Combine(Build(), other, detail::SetOp::Except, detail::Quantifier::All);
        }

        Query ExceptDistinct(const Query& other) const
        {
            return detail::Combine(Build(), other, detail::SetOp::Except, detail::Quantifier::Distinct);
        }
    };

    struct WindowStage : TailStage
    {
        WindowStage Window(std::string name, detail::WindowDef def) const
        {
            return detail::ChangedStage(*this, [&](detail::QueryNode& n)
            {
                n.Windows.emplace_back(std::move(name), std::move(def));
            });
        }
    };

    struct HavingStage : WindowStage
    {
        HavingStage Having(Expr condition) const
        {
            return detail::ChangedStage(*this, [&](detail::QueryNode& n)
            {
                n.Having = std::move(condition);
            });
        }
    };

    struct GroupByStage : HavingStage
    {
        template <typename... Groupings>
        GroupByStage GroupBy(Groupings... groupings) const
        {
            return detail::ChangedStage(*this, [&](detail::QueryNode& n)
            {
                detail::AppendGroupBy(n, detail::GroupMode::Default, std::move(groupings)...);
            });
        }

        template <typename... Groupings>
        GroupByStage GroupByAll(Groupings... groupings) const
        {
            return detail::ChangedStage(*this, [&](detail::QueryNode& n)
            {
                detail::AppendGroupBy(n, detail::GroupMode::All, std::move(groupings)...);
            });
        }

        template <typename... Groupings>
        GroupByStage GroupByDistinct(Groupings... groupings) const
        {
            return detail::ChangedStage(*this, [&](detail::QueryNode& n)
            {
                detail::AppendGroupBy(n, detail::GroupMode::Distinct, std::move(groupings)...);
            });
        }
    };

    struct WhereStage : GroupByStage
    {
        // Multiple conditions are AND-combined; repeated calls combine too.
        template <typename... Exprs>
        WhereStage Where(Exprs... exprs) const
        {
            return detail::ChangedStage(*this, [&](detail::QueryNode& n)
            {
                detail::AppendWhere(n, std::move(exprs)...);
            });
        }
    };

    struct FromStage : WhereStage
    {
        template <typename... Refs>
        FromStage From(Refs... refs) const
        {
            return detail::ChangedStage(*this, [&](detail::QueryNode& n)
            {
                detail::AppendFrom(n, std::move(refs)...);
            });
        }
    };

    struct SelectStage : FromStage
    {
    };

    // ---- SELECT entry ----

    struct AllTag
    {
    };

    inline constexpr AllTag All{};

    struct DistinctTag
    {
    };

    inline constexpr DistinctTag Distinct{};

    struct DistinctOnTag
    {
        std::vector<Expr> Exprs;
    };

    template <typename... Exprs>
    DistinctOnTag DistinctOn(Exprs... exprs)
    {
        return DistinctOnTag{{detail::ToExpr(std::move(exprs))...}};
    }

    namespace detail
    {
        template <typename... Targets>
        SelectStage MakeSelect(DistinctMode mode, std::vector<Expr> distinctOn, Targets... targets)
        {
            SelectStage stage;
            stage.N.Distinct = mode;
            stage.N.DistinctOnExprs = std::move(distinctOn);
            AppendTargets(stage.N, std::move(targets)...);
            return stage;
        }
    }

    template <typename... Targets>
    SelectStage Select(Targets... targets)
    {
        return detail::MakeSelect(detail::DistinctMode::None, {}, std::move(targets)...);
    }

    template <typename... Targets>
    SelectStage Select(AllTag, Targets... targets)
    {
        return detail::MakeSelect(detail::DistinctMode::All, {}, std::move(targets)...);
    }

    template <typename... Targets>
    SelectStage Select(DistinctTag, Targets... targets)
    {
        return detail::MakeSelect(detail::DistinctMode::Distinct, {}, std::move(targets)...);
    }

    template <typename... Targets>
    SelectStage Select(DistinctOnTag on, Targets... targets)
    {
        return detail::MakeSelect(detail::DistinctMode::DistinctOn, std::move(on.Exprs), std::move(targets)...);
    }

    // ---- WITH entry ----
    //
    // WITH precedes SELECT in the grammar, so it is an entry point too:
    // With(cte).With(cte2).Select(...) / WithRecursive(cte).Select(...).
    // The stage only offers .With(...) (append another CTE) and .Select(...)
    // (finish into the SELECT chain), so the call order is locked by type.
    namespace detail
    {
        template <typename... Targets>
        SelectStage FinishSelect(QueryNode node, DistinctMode mode, std::vector<Expr> distinctOn,
                                 Targets... targets)
        {
            SelectStage stage;
            stage.N = std::move(node);
            stage.N.Distinct = mode;
            stage.N.DistinctOnExprs = std::move(distinctOn);
            AppendTargets(stage.N, std::move(targets)...);
            return stage;
        }
    }

    struct WithStage
    {
        detail::QueryNode N;

        template <typename... Ctes>
        WithStage With(Ctes... ctes) const
        {
            return detail::ChangedStage(*this, [&](detail::QueryNode& n)
            {
                (n.Ctes.push_back(std::move(ctes)), ...);
            });
        }

        template <typename... Targets>
        SelectStage Select(Targets... targets) const
        {
            return detail::FinishSelect(N, detail::DistinctMode::None, {}, std::move(targets)...);
        }

        template <typename... Targets>
        SelectStage Select(AllTag, Targets... targets) const
        {
            return detail::FinishSelect(N, detail::DistinctMode::All, {}, std::move(targets)...);
        }

        template <typename... Targets>
        SelectStage Select(DistinctTag, Targets... targets) const
        {
            return detail::FinishSelect(N, detail::DistinctMode::Distinct, {}, std::move(targets)...);
        }

        template <typename... Targets>
        SelectStage Select(DistinctOnTag on, Targets... targets) const
        {
            return detail::FinishSelect(N, detail::DistinctMode::DistinctOn, std::move(on.Exprs),
                                        std::move(targets)...);
        }
    };

    template <typename... Ctes>
    WithStage With(Ctes... ctes)
    {
        WithStage stage;
        (stage.N.Ctes.push_back(std::move(ctes)), ...);
        return stage;
    }

    template <typename... Ctes>
    WithStage WithRecursive(Ctes... ctes)
    {
        WithStage stage;
        stage.N.Recursive = true;
        (stage.N.Ctes.push_back(std::move(ctes)), ...);
        return stage;
    }

    // TABLE name statement form.
    struct TableStmtStage : TailStage
    {
        TableStmtStage Only() const
        {
            return detail::ChangedStage(*this, [](detail::QueryNode& n) { n.TableOnly = true; });
        }

        TableStmtStage InheritStar() const
        {
            return detail::ChangedStage(*this, [](detail::QueryNode& n) { n.TableStar = true; });
        }
    };

    inline TableStmtStage TableStmt(std::string name)
    {
        TableStmtStage stage;
        stage.N.Core = detail::CoreKind::Table;
        stage.N.TableName = std::move(name);
        return stage;
    }

    // ---- Query immutable modifiers ----

    namespace detail
    {
        template <typename Change>
        Query ChangeQuery(const Query& query, Change&& change)
        {
            auto node = std::make_shared<detail::QueryNode>(*query.Node);
            change(*node);
            return Query{std::move(node)};
        }

        inline Query Combine(const Query& left, const Query& right, SetOp op, Quantifier quant)
        {
            auto node = std::make_shared<detail::QueryNode>();
            node->Core = detail::CoreKind::Compound;
            node->Op = op;
            node->Quant = quant;
            node->Left = left.Node;
            node->Right = right.Node;
            return Query{std::move(node)};
        }
    }

    inline Query Query::OrderBy(std::vector<OrderItem> items) const
    {
        return detail::ChangeQuery(*this, [&](detail::QueryNode& n) { n.OrderBy = std::move(items); });
    }

    inline Query Query::Limit(std::uint64_t count) const
    {
        return detail::ChangeQuery(*this, [&](detail::QueryNode& n)
        {
            n.HasLimit = true;
            n.LimitAll = false;
            n.LimitCount = count;
        });
    }

    inline Query Query::LimitAll() const
    {
        return detail::ChangeQuery(*this, [&](detail::QueryNode& n)
        {
            n.HasLimit = true;
            n.LimitAll = true;
        });
    }

    inline Query Query::Offset(std::uint64_t start) const
    {
        return detail::ChangeQuery(*this, [&](detail::QueryNode& n)
        {
            n.HasOffset = true;
            n.OffsetCount = start;
        });
    }

    inline Query Query::Fetch(FetchClause fetch) const
    {
        return detail::ChangeQuery(*this, [&](detail::QueryNode& n)
        {
            n.HasFetch = true;
            n.Fetch = fetch;
        });
    }

    inline Query Query::ForUpdate() const
    {
        return detail::ChangeQuery(*this, [](detail::QueryNode& n)
        {
            detail::AppendLock(n, detail::LockStrength::Update);
        });
    }

    inline Query Query::ForNoKeyUpdate() const
    {
        return detail::ChangeQuery(*this, [](detail::QueryNode& n)
        {
            detail::AppendLock(n, detail::LockStrength::NoKeyUpdate);
        });
    }

    inline Query Query::ForShare() const
    {
        return detail::ChangeQuery(*this, [](detail::QueryNode& n)
        {
            detail::AppendLock(n, detail::LockStrength::Share);
        });
    }

    inline Query Query::ForKeyShare() const
    {
        return detail::ChangeQuery(*this, [](detail::QueryNode& n)
        {
            detail::AppendLock(n, detail::LockStrength::KeyShare);
        });
    }

    inline Query Query::Of(std::vector<std::string> tables) const
    {
        return detail::ChangeQuery(*this, [&](detail::QueryNode& n)
        {
            detail::SetLockTables(n, std::move(tables));
        });
    }

    inline Query Query::NoWait() const
    {
        return detail::ChangeQuery(*this, [](detail::QueryNode& n)
        {
            detail::SetLockWait(n, detail::LockWait::NoWait);
        });
    }

    inline Query Query::SkipLocked() const
    {
        return detail::ChangeQuery(*this, [](detail::QueryNode& n)
        {
            detail::SetLockWait(n, detail::LockWait::SkipLocked);
        });
    }

    inline Query Query::Union(const Query& other) const
    {
        return detail::Combine(*this, other, detail::SetOp::Union, detail::Quantifier::None);
    }

    inline Query Query::UnionAll(const Query& other) const
    {
        return detail::Combine(*this, other, detail::SetOp::Union, detail::Quantifier::All);
    }

    inline Query Query::UnionDistinct(const Query& other) const
    {
        return detail::Combine(*this, other, detail::SetOp::Union, detail::Quantifier::Distinct);
    }

    inline Query Query::Intersect(const Query& other) const
    {
        return detail::Combine(*this, other, detail::SetOp::Intersect, detail::Quantifier::None);
    }

    inline Query Query::IntersectAll(const Query& other) const
    {
        return detail::Combine(*this, other, detail::SetOp::Intersect, detail::Quantifier::All);
    }

    inline Query Query::IntersectDistinct(const Query& other) const
    {
        return detail::Combine(*this, other, detail::SetOp::Intersect, detail::Quantifier::Distinct);
    }

    inline Query Query::Except(const Query& other) const
    {
        return detail::Combine(*this, other, detail::SetOp::Except, detail::Quantifier::None);
    }

    inline Query Query::ExceptAll(const Query& other) const
    {
        return detail::Combine(*this, other, detail::SetOp::Except, detail::Quantifier::All);
    }

    inline Query Query::ExceptDistinct(const Query& other) const
    {
        return detail::Combine(*this, other, detail::SetOp::Except, detail::Quantifier::Distinct);
    }

    // ---- Rendering ----

    // Owning view of rendered SQL. The exported Render function only moves
    // this value across the DLL boundary; the shared_ptr members are private
    // to each side's STL and the inline accessors give a stable C view.
    // Literal values never appear in Text: they render as $n parameters and
    // are collected into Params() in order of appearance, so the statement
    // can be handed to the engine as text + parameter list (no injection).
    struct SqlText
    {
        std::shared_ptr<const std::string> Text;
        std::shared_ptr<const std::vector<PgValue>> ParamValues;

        const char* Data() const noexcept
        {
            return Text ? Text->c_str() : "";
        }

        std::size_t Size() const noexcept
        {
            return Text ? Text->size() : 0;
        }

        // $n parameter values in order of appearance, type preserved;
        // empty when none.
        const std::vector<PgValue>& Params() const noexcept
        {
            static const std::vector<PgValue> empty;
            return ParamValues ? *ParamValues : empty;
        }
    };

    // The single exported entry point of the library.
    PGSQL_API SqlText Render(const Query& query);

    inline SqlText Query::ToSql() const
    {
        return Render(*this);
    }

    namespace Literals
    {
        // "users"_tbl is a table reference (Table("users")).
        inline TableRef operator""_tbl(const char* text, std::size_t length)
        {
            return Table(std::string(text, length));
        }
    }
}
