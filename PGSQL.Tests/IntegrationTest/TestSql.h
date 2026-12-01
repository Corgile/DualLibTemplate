#pragma once

#include <gtest/gtest.h>

#include <PGSQL/PGSQL.h>

#include <pg_query.h>

#include <string>
#include <vector>

namespace TestUtil
{
    // Runs the generated SQL through the real PostgreSQL parser
    // (libpg_query 18.1.0) and expects a successful parse.
    inline void ExpectValidSyntax(const std::string& sql)
    {
        const PgQueryParseResult result = pg_query_parse(sql.c_str());
        EXPECT_EQ(result.error, nullptr)
            << "pg_query rejected: " << sql
            << (result.error != nullptr ? "\n" + std::string(result.error->message) : "");
        pg_query_free_parse_result(result);
    }

    // Renders the query and validates the SQL against the PG parser.
    inline std::string Sql(const PGSQL::Query& query)
    {
        const PGSQL::SqlText text = query.ToSql();
        const std::string sql(text.Data(), text.Size());
        ExpectValidSyntax(sql);
        return sql;
    }

    // Same validation, returning the $n parameter values instead.
    inline std::vector<PGSQL::PgValue> Params(const PGSQL::Query& query)
    {
        const PGSQL::SqlText text = query.ToSql();
        const std::string sql(text.Data(), text.Size());
        ExpectValidSyntax(sql);
        return text.Params();
    }
}
