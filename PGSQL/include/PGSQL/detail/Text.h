#pragma once

#include <algorithm>
#include <cstring>
#include <string>

namespace PGSQL
{
    namespace detail
    {
        // PostgreSQL 16 reserved keywords (lowercase, sorted).
        inline constexpr const char* kReservedKeywords[] = {
            "all", "analyse", "analyze", "and", "any", "array", "as", "asc",
            "asymmetric", "authorization", "binary", "both", "case", "cast",
            "check", "collate", "column", "constraint", "create", "cross",
            "current_catalog", "current_date", "current_role", "current_schema",
            "current_time", "current_timestamp", "current_user", "default",
            "deferrable", "desc", "distinct", "do", "else", "end", "except",
            "false", "fetch", "for", "foreign", "freeze", "from", "full",
            "grant", "group", "having", "ilike", "in", "initially", "inner",
            "intersect", "into", "is", "isnull", "join", "lateral", "leading",
            "left", "like", "limit", "localtime", "localtimestamp", "natural",
            "not", "notnull", "null", "offset", "on", "only", "or", "order",
            "outer", "overlaps", "primary", "references", "returning", "right",
            "select", "session_user", "some", "symmetric", "tablesample", "then",
            "to", "trailing", "true", "union", "unique", "user", "using",
            "variadic", "verbose", "when", "where", "window", "with",
        };

        inline bool IsReservedKeyword(const std::string& word)
        {
            return std::binary_search(std::begin(kReservedKeywords), std::end(kReservedKeywords), word.c_str(),
                                      [](const char* a, const char* b) { return std::strcmp(a, b) < 0; });
        }

        // Appends a single identifier, double-quoting it when it is not a plain
        // lowercase identifier or collides with a reserved keyword.
        inline void AppendIdentifier(std::string& out, const std::string& name)
        {
            bool safe = !name.empty() && (name.front() == '_' || (name.front() >= 'a' && name.front() <= 'z'));
            if (safe)
            {
                for (char c : name)
                {
                    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '$')
                    {
                        continue;
                    }
                    safe = false;
                    break;
                }
            }
            if (safe && !IsReservedKeyword(name))
            {
                out += name;
                return;
            }
            out += '"';
            for (char c : name)
            {
                if (c == '"')
                {
                    out += "\"\"";
                }
                else
                {
                    out += c;
                }
            }
            out += '"';
        }

        // Appends a single-quoted string literal with '' escaping. Only used
        // where the grammar demands a constant (e.g. CYCLE mark values);
        // ordinary values render as $n parameters instead.
        inline void AppendStringLiteral(std::string& out, const std::string& value)
        {
            out += '\'';
            for (char c : value)
            {
                if (c == '\'')
                {
                    out += "''";
                }
                else
                {
                    out += c;
                }
            }
            out += '\'';
        }

        // Appends a dotted name (schema.table, u.*, ...), quoting each segment.
        inline void AppendDottedIdentifier(std::string& out, const std::string& dotted)
        {
            std::size_t start = 0;
            while (true)
            {
                const std::size_t dot = dotted.find('.', start);
                const std::string segment = dotted.substr(start, dot == std::string::npos ? dot : dot - start);
                if (segment == "*")
                {
                    out += '*';
                }
                else
                {
                    AppendIdentifier(out, segment);
                }
                if (dot == std::string::npos)
                {
                    break;
                }
                out += '.';
                start = dot + 1;
            }
        }
    }
}
