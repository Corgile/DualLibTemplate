#pragma once

#include <PGSQL/Query.h>

#include <string>
#include <vector>

namespace PGSQL
{
    namespace detail
    {
        // Rendering state: Text accumulates the SQL text; every literal value
        // becomes a $n placeholder whose raw value lands in Params, in order.
        struct RenderContext
        {
            std::string Text;
            std::vector<PgValue> Params;

            // Where the grammar only accepts constants (CYCLE mark values),
            // literals render inline instead of as $n parameters.
            bool InlineLiterals = false;

            // Appends a $n placeholder and binds the value to it.
            void Bind(const PgValue& value)
            {
                Params.push_back(value);
                Text += "$" + std::to_string(Params.size());
            }
        };

        void RenderExpression(RenderContext& ctx, const Expr& expr);

        // ORDER BY item with optional direction and nulls ordering.
        void RenderOrderItem(RenderContext& ctx, const OrderItem& item);

        // Window definition: (PARTITION BY ... ORDER BY ... frame).
        void RenderWindowDef(RenderContext& ctx, const WindowDef& def);

        // Renders a full statement: WITH prefix, core and tail clauses.
        void RenderQueryNode(RenderContext& ctx, const QueryNode& node);
    }
}
