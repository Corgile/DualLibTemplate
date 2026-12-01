#include "Internal.h"
#include "PGSQL/detail/Text.h"

#include <sstream>

namespace PGSQL
{
    namespace detail
    {
        namespace
        {
            using PGSQL::detail::ExprNode;
            using PGSQL::detail::ExprKind;
            using PGSQL::detail::Precedence;

            // Parenthesizes the operand when its precedence is greater-or-equal
            // to the threshold of the surrounding context.
            void RenderOperand(RenderContext& ctx, const Expr& expr, int threshold)
            {
                const bool paren = !expr.IsEmpty() && expr.Node->Prec >= threshold;
                if (paren)
                {
                    ctx.Text += '(';
                }
                RenderExpression(ctx, expr);
                if (paren)
                {
                    ctx.Text += ')';
                }
            }

            void RenderColumn(RenderContext& ctx, const ExprNode& node)
            {
                bool first = true;
                for (const std::string& segment : node.Segments)
                {
                    if (!first)
                    {
                        ctx.Text += '.';
                    }
                    first = false;
                    if (segment == "*")
                    {
                        ctx.Text += '*';
                    }
                    else
                    {
                        AppendIdentifier(ctx.Text, segment);
                    }
                }
            }

            void RenderFunc(RenderContext& ctx, const ExprNode& node)
            {
                AppendDottedIdentifier(ctx.Text, node.Text);
                ctx.Text += '(';
                if (node.FlagA)
                {
                    ctx.Text += "DISTINCT ";
                }
                if (node.FlagB)
                {
                    ctx.Text += '*';
                }
                else
                {
                    bool first = true;
                    for (const Expr& arg : node.Children)
                    {
                        if (!first)
                        {
                            ctx.Text += ", ";
                        }
                        first = false;
                        RenderExpression(ctx, arg);
                    }
                }
                ctx.Text += ')';
                if (!node.Extra.IsEmpty())
                {
                    ctx.Text += " FILTER (WHERE ";
                    RenderExpression(ctx, node.Extra);
                    ctx.Text += ')';
                }
            }

            void RenderUnary(RenderContext& ctx, const ExprNode& node)
            {
                const Expr& child = node.Children.front();
                if (node.FlagA) // postfix (IS NULL, IS TRUE, ...)
                {
                    RenderOperand(ctx, child, static_cast<int>(Precedence::Compare));
                    ctx.Text += " " + node.Text;
                    return;
                }
                const int threshold = node.Prec == static_cast<int>(Precedence::Not)
                                          ? static_cast<int>(Precedence::Not) + 1
                                          : static_cast<int>(Precedence::Mul);
                ctx.Text += node.Text + " ";
                // "--x" would read as a comment-like double negation; make
                // nested prefix operators explicit.
                const bool nestedUnary = child.Node->Prec < threshold && child.Node->Kind == ExprKind::Unary
                    && !child.Node->FlagA;
                if (nestedUnary)
                {
                    ctx.Text += '(';
                }
                RenderOperand(ctx, child, threshold);
                if (nestedUnary)
                {
                    ctx.Text += ')';
                }
            }

            void RenderBinary(RenderContext& ctx, const ExprNode& node)
            {
                int leftThreshold;
                int rightThreshold;
                if (node.Prec == static_cast<int>(Precedence::Compare))
                {
                    // Comparisons are non-associative: keep parens on both sides.
                    leftThreshold = rightThreshold = static_cast<int>(Precedence::Compare);
                }
                else
                {
                    // Left-associative: the left operand of equal precedence
                    // needs no parens, the right one does.
                    leftThreshold = node.Prec + 1;
                    rightThreshold = node.Prec;
                }
                RenderOperand(ctx, node.Children[0], leftThreshold);
                ctx.Text += " " + node.Text + " ";
                RenderOperand(ctx, node.Children[1], rightThreshold);
            }

            void RenderNary(RenderContext& ctx, const ExprNode& node)
            {
                const std::string separator = " " + node.Text + " ";
                bool first = true;
                for (const Expr& child : node.Children)
                {
                    if (!first)
                    {
                        ctx.Text += separator;
                    }
                    first = false;
                    RenderOperand(ctx, child, node.Prec + 1);
                }
            }

            void RenderBetween(RenderContext& ctx, const ExprNode& node)
            {
                RenderOperand(ctx, node.Children[0], static_cast<int>(Precedence::Compare));
                if (node.FlagA)
                {
                    ctx.Text += " NOT";
                }
                ctx.Text += " BETWEEN ";
                RenderOperand(ctx, node.Children[1], static_cast<int>(Precedence::Compare));
                ctx.Text += " AND ";
                RenderOperand(ctx, node.Children[2], static_cast<int>(Precedence::Compare));
            }

            void RenderInList(RenderContext& ctx, const ExprNode& node)
            {
                RenderOperand(ctx, node.Children[0], static_cast<int>(Precedence::Compare));
                if (node.FlagA)
                {
                    ctx.Text += " NOT";
                }
                ctx.Text += " IN ";
                if (node.FlagB)
                {
                    // Single subquery operand; Sub renders its own parentheses.
                    RenderExpression(ctx, node.Children[1]);
                    return;
                }
                ctx.Text += '(';
                bool first = true;
                for (std::size_t i = 1; i < node.Children.size(); ++i)
                {
                    if (!first)
                    {
                        ctx.Text += ", ";
                    }
                    first = false;
                    RenderExpression(ctx, node.Children[i]);
                }
                ctx.Text += ')';
            }

            void RenderLike(RenderContext& ctx, const ExprNode& node)
            {
                RenderOperand(ctx, node.Children[0], static_cast<int>(Precedence::Compare));
                if (node.FlagA)
                {
                    ctx.Text += " NOT";
                }
                ctx.Text += " " + node.Text + " ";
                RenderOperand(ctx, node.Children[1], static_cast<int>(Precedence::Compare));
            }

            void RenderOver(RenderContext& ctx, const ExprNode& node)
            {
                RenderExpression(ctx, node.Children[0]);
                ctx.Text += " OVER ";
                if (node.FlagA)
                {
                    RenderWindowDef(ctx, node.Window);
                    return;
                }
                AppendIdentifier(ctx.Text, node.Text);
            }

            void RenderAnyAll(RenderContext& ctx, const ExprNode& node)
            {
                ctx.Text += node.FlagA ? "ALL " : "ANY ";
                const Expr& child = node.Children.front();
                if (child.Node->Kind == ExprKind::Sub)
                {
                    // Sub renders its own parentheses.
                    RenderExpression(ctx, child);
                    return;
                }
                ctx.Text += '(';
                RenderExpression(ctx, child);
                ctx.Text += ')';
            }

            // CASE [operand] WHEN c THEN r ... [ELSE e] END. An odd child
            // count means the first child is the operand (pairs are even).
            void RenderCase(RenderContext& ctx, const ExprNode& node)
            {
                ctx.Text += "CASE";
                std::size_t index = 0;
                if (node.Children.size() % 2 == 1)
                {
                    ctx.Text += ' ';
                    RenderExpression(ctx, node.Children[0]);
                    index = 1;
                }
                for (; index + 1 < node.Children.size(); index += 2)
                {
                    ctx.Text += " WHEN ";
                    RenderExpression(ctx, node.Children[index]);
                    ctx.Text += " THEN ";
                    RenderExpression(ctx, node.Children[index + 1]);
                }
                if (!node.Extra.IsEmpty())
                {
                    ctx.Text += " ELSE ";
                    RenderExpression(ctx, node.Extra);
                }
                ctx.Text += " END";
            }

            // Renders a value inline for grammar-constant positions (CYCLE
            // mark values). String values are quoted, booleans render as the
            // true/false keywords.
            void AppendValueInline(RenderContext& ctx, const PgValue& value)
            {
                struct Visitor
                {
                    RenderContext& Ctx;

                    void operator()(std::nullptr_t) const
                    {
                        Ctx.Text += "NULL";
                    }

                    void operator()(bool value) const
                    {
                        Ctx.Text += value ? "true" : "false";
                    }

                    void operator()(std::int64_t value) const
                    {
                        Ctx.Text += std::to_string(value);
                    }

                    void operator()(double value) const
                    {
                        std::ostringstream out;
                        out << value;
                        Ctx.Text += out.str();
                    }

                    void operator()(const std::string& value) const
                    {
                        AppendStringLiteral(Ctx.Text, value);
                    }
                };
                std::visit(Visitor{ctx}, value);
            }

            void RenderFrameBound(RenderContext& ctx, const FrameBound& bound)
            {
                switch (bound.Kind)
                {
                case FrameBoundKind::UnboundedPreceding:
                    ctx.Text += "UNBOUNDED PRECEDING";
                    return;
                case FrameBoundKind::Preceding:
                    ctx.Text += std::to_string(bound.Offset) + " PRECEDING";
                    return;
                case FrameBoundKind::CurrentRow:
                    ctx.Text += "CURRENT ROW";
                    return;
                case FrameBoundKind::Following:
                    ctx.Text += std::to_string(bound.Offset) + " FOLLOWING";
                    return;
                case FrameBoundKind::UnboundedFollowing:
                    ctx.Text += "UNBOUNDED FOLLOWING";
                    return;
                }
            }

            void RenderFrame(RenderContext& ctx, const FrameClause& frame)
            {
                switch (frame.Mode)
                {
                case FrameMode::Rows:
                    ctx.Text += "ROWS ";
                    break;
                case FrameMode::Range:
                    ctx.Text += "RANGE ";
                    break;
                case FrameMode::Groups:
                    ctx.Text += "GROUPS ";
                    break;
                }
                if (frame.IsBetween)
                {
                    ctx.Text += "BETWEEN ";
                    RenderFrameBound(ctx, frame.Start);
                    ctx.Text += " AND ";
                    RenderFrameBound(ctx, frame.End);
                }
                else
                {
                    RenderFrameBound(ctx, frame.Start);
                }
                switch (frame.Exclusion)
                {
                case FrameExclusion::CurrentRow:
                    ctx.Text += " EXCLUDE CURRENT ROW";
                    break;
                case FrameExclusion::Group:
                    ctx.Text += " EXCLUDE GROUP";
                    break;
                case FrameExclusion::Ties:
                    ctx.Text += " EXCLUDE TIES";
                    break;
                case FrameExclusion::NoOthers:
                    ctx.Text += " EXCLUDE NO OTHERS";
                    break;
                default:
                    break;
                }
            }
        }

        void RenderOrderItem(RenderContext& ctx, const OrderItem& item)
        {
            RenderExpression(ctx, item.Expression);
            switch (item.Direction)
            {
            case OrderDirection::Asc:
                ctx.Text += " ASC";
                break;
            case OrderDirection::Desc:
                ctx.Text += " DESC";
                break;
            case OrderDirection::Using:
                ctx.Text += " USING " + item.UsingOperator;
                break;
            default:
                break;
            }
            switch (item.Nulls)
            {
            case NullsOrder::First:
                ctx.Text += " NULLS FIRST";
                break;
            case NullsOrder::Last:
                ctx.Text += " NULLS LAST";
                break;
            default:
                break;
            }
        }

        void RenderWindowDef(RenderContext& ctx, const WindowDef& def)
        {
            ctx.Text += '(';
            bool wrote = false;
            const auto space = [&]()
            {
                if (wrote)
                {
                    ctx.Text += ' ';
                }
                wrote = true;
            };
            if (!def.PartitionBy.empty())
            {
                space();
                ctx.Text += "PARTITION BY ";
                bool first = true;
                for (const Expr& expr : def.PartitionBy)
                {
                    if (!first)
                    {
                        ctx.Text += ", ";
                    }
                    first = false;
                    RenderExpression(ctx, expr);
                }
            }
            if (!def.OrderBy.empty())
            {
                space();
                ctx.Text += "ORDER BY ";
                bool first = true;
                for (const OrderItem& item : def.OrderBy)
                {
                    if (!first)
                    {
                        ctx.Text += ", ";
                    }
                    first = false;
                    RenderOrderItem(ctx, item);
                }
            }
            if (def.HasFrame)
            {
                space();
                RenderFrame(ctx, def.FrameSpec);
            }
            ctx.Text += ')';
        }

        void RenderExpression(RenderContext& ctx, const Expr& expr)
        {
            if (expr.IsEmpty())
            {
                return;
            }
            const ExprNode& node = *expr.Node;
            switch (node.Kind)
            {
            case ExprKind::Literal:
                // Values never inline: emit a placeholder and bind the raw
                // value. FlagA marks keyword-style literals (NULL). Grammar-
                // constant contexts (InlineLiterals) render the value inline.
                if (node.FlagA || ctx.InlineLiterals)
                {
                    AppendValueInline(ctx, node.Value);
                    return;
                }
                ctx.Bind(node.Value);
                return;
            case ExprKind::Param:
            case ExprKind::Raw:
                ctx.Text += node.Text;
                return;
            case ExprKind::Column:
                RenderColumn(ctx, node);
                return;
            case ExprKind::Star:
                ctx.Text += '*';
                return;
            case ExprKind::Func:
                RenderFunc(ctx, node);
                return;
            case ExprKind::Cast:
                RenderOperand(ctx, node.Children.front(), static_cast<int>(Precedence::Unary));
                ctx.Text += "::" + node.Text;
                return;
            case ExprKind::Unary:
                RenderUnary(ctx, node);
                return;
            case ExprKind::Binary:
                RenderBinary(ctx, node);
                return;
            case ExprKind::Nary:
                RenderNary(ctx, node);
                return;
            case ExprKind::Between:
                RenderBetween(ctx, node);
                return;
            case ExprKind::InList:
                RenderInList(ctx, node);
                return;
            case ExprKind::Like:
                RenderLike(ctx, node);
                return;
            case ExprKind::Over:
                RenderOver(ctx, node);
                return;
            case ExprKind::Filter:
                RenderExpression(ctx, node.Children[0]);
                ctx.Text += " FILTER (WHERE ";
                RenderExpression(ctx, node.Extra);
                ctx.Text += ')';
                return;
            case ExprKind::AnyAll:
                RenderAnyAll(ctx, node);
                return;
            case ExprKind::Exists:
                ctx.Text += "EXISTS ";
                RenderExpression(ctx, node.Children[0]);
                return;
            case ExprKind::CaseExpr:
                RenderCase(ctx, node);
                return;
            case ExprKind::Row:
                ctx.Text += '(';
                {
                    bool first = true;
                    for (const Expr& child : node.Children)
                    {
                        if (!first)
                        {
                            ctx.Text += ", ";
                        }
                        first = false;
                        RenderExpression(ctx, child);
                    }
                }
                ctx.Text += ')';
                return;
            case ExprKind::Array:
                ctx.Text += "ARRAY[";
                {
                    bool first = true;
                    for (const Expr& child : node.Children)
                    {
                        if (!first)
                        {
                            ctx.Text += ", ";
                        }
                        first = false;
                        RenderExpression(ctx, child);
                    }
                }
                ctx.Text += ']';
                return;
            case ExprKind::Subscript:
                RenderOperand(ctx, node.Children[0], static_cast<int>(Precedence::Cast));
                ctx.Text += '[';
                RenderExpression(ctx, node.Children[1]);
                ctx.Text += ']';
                return;
            case ExprKind::Sub:
                ctx.Text += '(';
                RenderQueryNode(ctx, *node.Sub);
                ctx.Text += ')';
                return;
            }
        }
    }
}
