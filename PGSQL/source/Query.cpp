#include "Internal.h"
#include "PGSQL/detail/Text.h"

namespace PGSQL
{
    namespace detail
    {
        namespace
        {
            void RenderGrouping(RenderContext& ctx, const GroupingData& grouping)
            {
                switch (grouping.Kind)
                {
                case GroupingKind::Empty:
                    ctx.Text += "()";
                    return;
                case GroupingKind::Single:
                    RenderExpression(ctx, grouping.Elements.front());
                    return;
                case GroupingKind::List:
                    ctx.Text += '(';
                    break;
                case GroupingKind::Rollup:
                    ctx.Text += "ROLLUP(";
                    break;
                case GroupingKind::Cube:
                    ctx.Text += "CUBE(";
                    break;
                case GroupingKind::Sets:
                    break;
                }
                if (grouping.Kind == GroupingKind::Sets)
                {
                    ctx.Text += "GROUPING SETS(";
                    bool first = true;
                    for (const GroupingData& set : grouping.Sets)
                    {
                        if (!first)
                        {
                            ctx.Text += ", ";
                        }
                        first = false;
                        RenderGrouping(ctx, set);
                    }
                    ctx.Text += ')';
                    return;
                }
                bool first = true;
                for (const Expr& element : grouping.Elements)
                {
                    if (!first)
                    {
                        ctx.Text += ", ";
                    }
                    first = false;
                    RenderExpression(ctx, element);
                }
                ctx.Text += ')';
            }

            void RenderAlias(RenderContext& ctx, const TableRefData& ref)
            {
                if (ref.Alias.empty())
                {
                    return;
                }
                ctx.Text += " AS ";
                AppendIdentifier(ctx.Text, ref.Alias);
                if (!ref.ColumnAliases.empty())
                {
                    ctx.Text += " (";
                    bool first = true;
                    for (const std::string& column : ref.ColumnAliases)
                    {
                        if (!first)
                        {
                            ctx.Text += ", ";
                        }
                        first = false;
                        AppendIdentifier(ctx.Text, column);
                    }
                    ctx.Text += ')';
                }
            }

            const char* JoinKeyword(JoinType type)
            {
                switch (type)
                {
                case JoinType::Inner:
                    return "JOIN";
                case JoinType::Left:
                    return "LEFT JOIN";
                case JoinType::Right:
                    return "RIGHT JOIN";
                case JoinType::Full:
                    return "FULL JOIN";
                case JoinType::Cross:
                    return "CROSS JOIN";
                case JoinType::Natural:
                    return "NATURAL JOIN";
                case JoinType::NaturalLeft:
                    return "NATURAL LEFT JOIN";
                case JoinType::NaturalRight:
                    return "NATURAL RIGHT JOIN";
                case JoinType::NaturalFull:
                    return "NATURAL FULL JOIN";
                }
                return "JOIN";
            }

            void RenderTableRef(RenderContext& ctx, const TableRefData& ref)
            {
                switch (ref.Kind)
                {
                case TableRefKind::Table:
                    {
                        if (ref.Only)
                        {
                            ctx.Text += "ONLY ";
                        }
                        AppendDottedIdentifier(ctx.Text, ref.Name);
                        if (ref.InheritStar)
                        {
                            ctx.Text += '*';
                        }
                        RenderAlias(ctx, ref);
                        if (ref.HasSample)
                        {
                            ctx.Text += " TABLESAMPLE ";
                            AppendIdentifier(ctx.Text, ref.SampleMethod);
                            ctx.Text += '(';
                            bool first = true;
                            for (const Expr& arg : ref.SampleArgs)
                            {
                                if (!first)
                                {
                                    ctx.Text += ", ";
                                }
                                first = false;
                                RenderExpression(ctx, arg);
                            }
                            ctx.Text += ')';
                            if (ref.HasSeed)
                            {
                                ctx.Text += " REPEATABLE (";
                                RenderExpression(ctx, ref.Seed);
                                ctx.Text += ')';
                            }
                        }
                        return;
                    }
                case TableRefKind::Sub:
                    {
                        if (ref.Lateral)
                        {
                            ctx.Text += "LATERAL ";
                        }
                        ctx.Text += '(';
                        RenderQueryNode(ctx, *ref.Sub);
                        ctx.Text += ')';
                        RenderAlias(ctx, ref);
                        return;
                    }
                case TableRefKind::Func:
                    {
                        AppendDottedIdentifier(ctx.Text, ref.Name);
                        ctx.Text += '(';
                        bool first = true;
                        for (const Expr& arg : ref.FuncArgs)
                        {
                            if (!first)
                            {
                                ctx.Text += ", ";
                            }
                            first = false;
                            RenderExpression(ctx, arg);
                        }
                        ctx.Text += ')';
                        if (ref.WithOrdinality)
                        {
                            ctx.Text += " WITH ORDINALITY";
                        }
                        if (ref.HasColumnDefs)
                        {
                            ctx.Text += " AS ";
                            if (!ref.Alias.empty())
                            {
                                AppendIdentifier(ctx.Text, ref.Alias);
                                ctx.Text += ' ';
                            }
                            ctx.Text += '(';
                            first = true;
                            for (const ColumnDef& def : ref.ColumnDefs)
                            {
                                if (!first)
                                {
                                    ctx.Text += ", ";
                                }
                                first = false;
                                AppendIdentifier(ctx.Text, def.Name);
                                ctx.Text += ' ';
                                ctx.Text += def.Type;
                            }
                            ctx.Text += ')';
                            return;
                        }
                        RenderAlias(ctx, ref);
                        return;
                    }
                case TableRefKind::RowsFrom:
                    {
                        ctx.Text += "ROWS FROM (";
                        bool first = true;
                        for (const TableRefData& item : ref.RowsFromItems)
                        {
                            if (!first)
                            {
                                ctx.Text += ", ";
                            }
                            first = false;
                            RenderTableRef(ctx, item);
                        }
                        ctx.Text += ')';
                        if (ref.WithOrdinality)
                        {
                            ctx.Text += " WITH ORDINALITY";
                        }
                        RenderAlias(ctx, ref);
                        return;
                    }
                case TableRefKind::Join:
                    {
                        RenderTableRef(ctx, *ref.Left);
                        ctx.Text += ' ';
                        ctx.Text += JoinKeyword(ref.Join);
                        ctx.Text += ' ';
                        RenderTableRef(ctx, *ref.Right);
                        if (ref.Condition == JoinCondition::On)
                        {
                            ctx.Text += " ON ";
                            RenderExpression(ctx, ref.OnExpression);
                        }
                        else if (ref.Condition == JoinCondition::Using)
                        {
                            ctx.Text += " USING (";
                            bool first = true;
                            for (const std::string& column : ref.UsingColumns)
                            {
                                if (!first)
                                {
                                    ctx.Text += ", ";
                                }
                                first = false;
                                AppendIdentifier(ctx.Text, column);
                            }
                            ctx.Text += ')';
                            if (!ref.UsingAlias.empty())
                            {
                                ctx.Text += " AS ";
                                AppendIdentifier(ctx.Text, ref.UsingAlias);
                            }
                        }
                        return;
                    }
                }
            }

            void RenderCte(RenderContext& ctx, const CommonTableExpr& cte)
            {
                AppendIdentifier(ctx.Text, cte.Name);
                if (!cte.Columns.empty())
                {
                    ctx.Text += " (";
                    bool first = true;
                    for (const std::string& column : cte.Columns)
                    {
                        if (!first)
                        {
                            ctx.Text += ", ";
                        }
                        first = false;
                        AppendIdentifier(ctx.Text, column);
                    }
                    ctx.Text += ')';
                }
                ctx.Text += " AS ";
                if (cte.Materialization == CteMaterialization::Materialized)
                {
                    ctx.Text += "MATERIALIZED ";
                }
                else if (cte.Materialization == CteMaterialization::NotMaterialized)
                {
                    ctx.Text += "NOT MATERIALIZED ";
                }
                ctx.Text += '(';
                RenderQueryNode(ctx, *cte.Statement);
                ctx.Text += ')';
                if (cte.Search != CteSearchKind::None)
                {
                    ctx.Text += cte.Search == CteSearchKind::BreadthFirst
                                    ? " SEARCH BREADTH FIRST BY "
                                    : " SEARCH DEPTH FIRST BY ";
                    bool first = true;
                    for (const std::string& column : cte.SearchColumns)
                    {
                        if (!first)
                        {
                            ctx.Text += ", ";
                        }
                        first = false;
                        AppendIdentifier(ctx.Text, column);
                    }
                    ctx.Text += " SET ";
                    AppendIdentifier(ctx.Text, cte.SearchSetColumn);
                }
                if (cte.HasCycle)
                {
                    ctx.Text += " CYCLE ";
                    bool first = true;
                    for (const std::string& column : cte.CycleColumns)
                    {
                        if (!first)
                        {
                            ctx.Text += ", ";
                        }
                        first = false;
                        AppendIdentifier(ctx.Text, column);
                    }
                    ctx.Text += " SET ";
                    AppendIdentifier(ctx.Text, cte.CycleMarkColumn);
                    // Cycle mark values must be constants in the grammar, so
                    // they render inline instead of as $n parameters.
                    ctx.InlineLiterals = true;
                    ctx.Text += " TO ";
                    RenderExpression(ctx, cte.CycleMarkValue);
                    ctx.Text += " DEFAULT ";
                    RenderExpression(ctx, cte.CycleDefaultValue);
                    ctx.InlineLiterals = false;
                    ctx.Text += " USING ";
                    AppendIdentifier(ctx.Text, cte.CyclePathColumn);
                }
            }

            void RenderSimpleCore(RenderContext& ctx, const QueryNode& node)
            {
                ctx.Text += "SELECT";
                if (node.Distinct == DistinctMode::All)
                {
                    ctx.Text += " ALL";
                }
                else if (node.Distinct == DistinctMode::Distinct)
                {
                    ctx.Text += " DISTINCT";
                }
                else if (node.Distinct == DistinctMode::DistinctOn)
                {
                    ctx.Text += " DISTINCT ON (";
                    bool first = true;
                    for (const Expr& expr : node.DistinctOnExprs)
                    {
                        if (!first)
                        {
                            ctx.Text += ", ";
                        }
                        first = false;
                        RenderExpression(ctx, expr);
                    }
                    ctx.Text += ')';
                }
                bool first = true;
                for (const Target& target : node.Targets)
                {
                    if (!first)
                    {
                        ctx.Text += ',';
                    }
                    first = false;
                    ctx.Text += ' ';
                    RenderExpression(ctx, target.Expression);
                    if (!target.Alias.empty())
                    {
                        ctx.Text += " AS ";
                        AppendIdentifier(ctx.Text, target.Alias);
                    }
                }
                if (!node.From.empty())
                {
                    ctx.Text += " FROM ";
                    first = true;
                    for (const TableRef& ref : node.From)
                    {
                        if (!first)
                        {
                            ctx.Text += ", ";
                        }
                        first = false;
                        RenderTableRef(ctx, ref.D);
                    }
                }
                if (!node.Where.IsEmpty())
                {
                    ctx.Text += " WHERE ";
                    RenderExpression(ctx, node.Where);
                }
                if (!node.GroupBy.empty())
                {
                    ctx.Text += " GROUP BY";
                    if (node.GroupByMode == GroupMode::All)
                    {
                        ctx.Text += " ALL ";
                    }
                    else if (node.GroupByMode == GroupMode::Distinct)
                    {
                        ctx.Text += " DISTINCT ";
                    }
                    else
                    {
                        ctx.Text += ' ';
                    }
                    first = true;
                    for (const GroupingData& grouping : node.GroupBy)
                    {
                        if (!first)
                        {
                            ctx.Text += ", ";
                        }
                        first = false;
                        RenderGrouping(ctx, grouping);
                    }
                }
                if (!node.Having.IsEmpty())
                {
                    ctx.Text += " HAVING ";
                    RenderExpression(ctx, node.Having);
                }
                if (!node.Windows.empty())
                {
                    ctx.Text += " WINDOW ";
                    first = true;
                    for (const std::pair<std::string, WindowDef>& window : node.Windows)
                    {
                        if (!first)
                        {
                            ctx.Text += ", ";
                        }
                        first = false;
                        AppendIdentifier(ctx.Text, window.first);
                        ctx.Text += " AS ";
                        RenderWindowDef(ctx, window.second);
                    }
                }
            }

            void RenderTail(RenderContext& ctx, const QueryNode& node)
            {
                if (!node.OrderBy.empty())
                {
                    ctx.Text += " ORDER BY ";
                    bool first = true;
                    for (const OrderItem& item : node.OrderBy)
                    {
                        if (!first)
                        {
                            ctx.Text += ", ";
                        }
                        first = false;
                        RenderOrderItem(ctx, item);
                    }
                }
                if (node.HasLimit)
                {
                    ctx.Text += node.LimitAll ? " LIMIT ALL" : " LIMIT " + std::to_string(node.LimitCount);
                }
                if (node.HasOffset)
                {
                    ctx.Text += " OFFSET " + std::to_string(node.OffsetCount) + " ROWS";
                }
                if (node.HasFetch)
                {
                    ctx.Text += node.Fetch.Next ? " FETCH NEXT" : " FETCH FIRST";
                    if (node.Fetch.HasCount)
                    {
                        ctx.Text += " " + std::to_string(node.Fetch.Count);
                    }
                    ctx.Text += node.Fetch.SingularRow ? " ROW" : " ROWS";
                    ctx.Text += node.Fetch.Ties ? " WITH TIES" : " ONLY";
                }
                for (const LockData& lock : node.Locks)
                {
                    switch (lock.Strength)
                    {
                    case LockStrength::Update:
                        ctx.Text += " FOR UPDATE";
                        break;
                    case LockStrength::NoKeyUpdate:
                        ctx.Text += " FOR NO KEY UPDATE";
                        break;
                    case LockStrength::Share:
                        ctx.Text += " FOR SHARE";
                        break;
                    case LockStrength::KeyShare:
                        ctx.Text += " FOR KEY SHARE";
                        break;
                    }
                    if (!lock.Tables.empty())
                    {
                        ctx.Text += " OF ";
                        bool first = true;
                        for (const std::string& table : lock.Tables)
                        {
                            if (!first)
                            {
                                ctx.Text += ", ";
                            }
                            first = false;
                            AppendDottedIdentifier(ctx.Text, table);
                        }
                    }
                    if (lock.Wait == LockWait::NoWait)
                    {
                        ctx.Text += " NOWAIT";
                    }
                    else if (lock.Wait == LockWait::SkipLocked)
                    {
                        ctx.Text += " SKIP LOCKED";
                    }
                }
            }

            // Renders core and tail, without the WITH prefix. Used recursively
            // for compound operands and subqueries.
            void RenderStatement(RenderContext& ctx, const QueryNode& node)
            {
                if (!node.Ctes.empty())
                {
                    ctx.Text += "WITH ";
                    if (node.Recursive)
                    {
                        ctx.Text += "RECURSIVE ";
                    }
                    bool first = true;
                    for (const CommonTableExpr& cte : node.Ctes)
                    {
                        if (!first)
                        {
                            ctx.Text += ", ";
                        }
                        first = false;
                        RenderCte(ctx, cte);
                    }
                    ctx.Text += ' ';
                }
                switch (node.Core)
                {
                case CoreKind::Simple:
                    RenderSimpleCore(ctx, node);
                    break;
                case CoreKind::Table:
                    ctx.Text += "TABLE ";
                    if (node.TableOnly)
                    {
                        ctx.Text += "ONLY ";
                    }
                    AppendDottedIdentifier(ctx.Text, node.TableName);
                    if (node.TableStar)
                    {
                        ctx.Text += '*';
                    }
                    break;
                case CoreKind::Compound:
                    {
                        const char* op = node.Op == SetOp::Union
                                             ? "UNION"
                                             : node.Op == SetOp::Intersect
                                             ? "INTERSECT"
                                             : "EXCEPT";
                        ctx.Text += '(';
                        RenderStatement(ctx, *node.Left);
                        ctx.Text += ") ";
                        ctx.Text += op;
                        if (node.Quant == Quantifier::All)
                        {
                            ctx.Text += " ALL";
                        }
                        else if (node.Quant == Quantifier::Distinct)
                        {
                            ctx.Text += " DISTINCT";
                        }
                        ctx.Text += " (";
                        RenderStatement(ctx, *node.Right);
                        ctx.Text += ')';
                        break;
                    }
                }
                RenderTail(ctx, node);
            }
        }

        void RenderQueryNode(RenderContext& ctx, const QueryNode& node)
        {
            RenderStatement(ctx, node);
        }
    }

    SqlText Render(const Query& query)
    {
        if (query.IsEmpty())
        {
            return SqlText{};
        }
        detail::RenderContext ctx;
        detail::RenderQueryNode(ctx, *query.Node);
        return SqlText{
            std::make_shared<const std::string>(std::move(ctx.Text)),
            std::make_shared<const std::vector<PgValue>>(std::move(ctx.Params))
        };
    }
}
