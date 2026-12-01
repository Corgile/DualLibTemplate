#include "TestSql.h"

using namespace PGSQL;
using namespace PGSQL::Literals;
using TestUtil::Sql;
using TestUtil::Params;

// ---- String family ----

TEST(FunctionTest, StringConcatOperator)
{
    EXPECT_EQ(Sql(Select(Concat(Col("a"), Col("b")))),
              "SELECT a || b");
    const Query query = Select(Concat(Col("first"), Str(" ")));
    EXPECT_EQ(Sql(query), "SELECT first || $1");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{ std::string{" "} }));
    // Left-associative chaining renders flat; right nesting keeps parens.
    EXPECT_EQ(Sql(Select(Concat(Concat(Col("a"), Col("b")), Col("c")))),
              "SELECT a || b || c");
    EXPECT_EQ(Sql(Select(Concat(Col("a"), Concat(Col("b"), Col("c"))))),
              "SELECT a || (b || c)");
}

TEST(FunctionTest, StringFunctions)
{
    // Common functions have named callables; anything else goes through
    // the "name"_func literal.
    EXPECT_EQ(Sql(Select(Upper("name"))), "SELECT upper(name)");
    EXPECT_EQ(Sql(Select(Lower("name"))), "SELECT lower(name)");
    const Query concatQuery = Select("concat"_func("a", Str(" "), "b"));
    EXPECT_EQ(Sql(concatQuery), "SELECT concat(a, $1, b)");
    EXPECT_EQ(Params(concatQuery), (std::vector<PgValue>{ std::string{" "} }));
    EXPECT_EQ(Sql(Select(Length("name"))), "SELECT length(name)");
    const Query substringQuery = Select(Substring("name", 1, 3));
    EXPECT_EQ(Sql(substringQuery), "SELECT substring(name, $1, $2)");
    EXPECT_EQ(Params(substringQuery), (std::vector<PgValue>{ std::int64_t{1}, std::int64_t{3} }));
    const Query replaceQuery = Select(Replace("name", "a", "b"));
    EXPECT_EQ(Sql(replaceQuery), "SELECT replace(name, $1, $2)");
    EXPECT_EQ(Params(replaceQuery), (std::vector<PgValue>{ std::string{"a"}, std::string{"b"} }));
    EXPECT_EQ(Sql(Select(ConcatWs(Str("-"), "a", "b", 1))),
              "SELECT concat_ws($1, a, b, $2)");
}

// ---- Aggregate family ----

TEST(FunctionTest, AggregateFunctions)
{
    EXPECT_EQ(Sql(Select(Count(Col("id")))), "SELECT count(id)");
    EXPECT_EQ(Sql(Select(Sum(Col("total")))), "SELECT sum(total)");
    EXPECT_EQ(Sql(Select(Avg(Col("price")))), "SELECT avg(price)");
    EXPECT_EQ(Sql(Select(Min(Col("price")))), "SELECT min(price)");
    EXPECT_EQ(Sql(Select(Max(Col("price")))), "SELECT max(price)");
    const Query aggQuery = Select(StringAgg("name", ", "));
    EXPECT_EQ(Sql(aggQuery), "SELECT string_agg(name, $1)");
    EXPECT_EQ(Params(aggQuery), (std::vector<PgValue>{ std::string{", "} }));
    EXPECT_EQ(Sql(Select(ArrayAgg("id"))),
              "SELECT array_agg(id)");
}

TEST(FunctionTest, AggregateModifiers)
{
    FuncOptions distinct;
    distinct.Distinct = true;
    EXPECT_EQ(Sql(Select(Sum(Col("amount"), distinct))),
              "SELECT sum(DISTINCT amount)");
    FuncOptions filter;
    filter.Filter = Col("paid") == Bool(true);
    const Query query = Select(Count(Col("id"), filter));
    EXPECT_EQ(Sql(query), "SELECT count(id) FILTER (WHERE paid = $1)");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{ true }));
    EXPECT_EQ(Sql(Select(CountStar())), "SELECT count(*)");
}

// ---- Conditional family ----

TEST(FunctionTest, ConditionalFunctions)
{
    const Query coalesceQuery = Select(Coalesce("nick", "name", Str("anon")));
    EXPECT_EQ(Sql(coalesceQuery), "SELECT coalesce(nick, name, $1)");
    EXPECT_EQ(Params(coalesceQuery), (std::vector<PgValue>{ std::string{"anon"} }));
    EXPECT_EQ(Sql(Select(Nullif("a", 0))),
              "SELECT nullif(a, $1)");
    const Query greatestQuery = Select(Greatest(1, 2, 3));
    EXPECT_EQ(Sql(greatestQuery), "SELECT greatest($1, $2, $3)");
    EXPECT_EQ(Params(greatestQuery), (std::vector<PgValue>{ std::int64_t{1}, std::int64_t{2}, std::int64_t{3} }));
    EXPECT_EQ(Sql(Select(Least("a", "b"))),
              "SELECT least(a, b)");
}

// ---- Math family ----

TEST(FunctionTest, MathFunctions)
{
    EXPECT_EQ(Sql(Select(Abs("x"))), "SELECT abs(x)");
    EXPECT_EQ(Sql(Select(Round("v", 2))), "SELECT round(v, $1)");
    const Query powerQuery = Select(Power(2, 10));
    EXPECT_EQ(Sql(powerQuery), "SELECT power($1, $2)");
    EXPECT_EQ(Params(powerQuery), (std::vector<PgValue>{ std::int64_t{2}, std::int64_t{10} }));
    EXPECT_EQ(Sql(Select(Mod("a", 3))), "SELECT mod(a, $1)");
}

// ---- Date/time family ----

TEST(FunctionTest, DateTimeFunctions)
{
    EXPECT_EQ(Sql(Select(Now())), "SELECT now()");
    // Field arguments are values by meaning, so they become parameters.
    const Query truncQuery = Select(DateTrunc("day", Now()));
    EXPECT_EQ(Sql(truncQuery), "SELECT date_trunc($1, now())");
    EXPECT_EQ(Params(truncQuery), (std::vector<PgValue>{ std::string{"day"} }));
    EXPECT_EQ(Sql(Select(DatePart("year", "ts"))),
              "SELECT date_part($1, ts)");
    EXPECT_EQ(Sql(Select(ToChar("d"_col, "YYYY-MM-DD"))),
              "SELECT to_char(d, $1)");
    EXPECT_EQ(Sql(Select(Age("born_at"))),
              "SELECT age(born_at)");
}

// ---- CASE / ROW / ARRAY constructs ----

TEST(FunctionTest, CaseExpression)
{
    const Expr grade = Case()
                       .When(Col("score") >= 90, Str("A"))
                       .When(Col("score") >= 60, Str("B"))
                       .Else(Str("F"))
                       .End();
    const Query query = Select(grade);
    EXPECT_EQ(Sql(query), "SELECT CASE WHEN score >= $1 THEN $2 WHEN score >= $3 THEN $4 ELSE $5 END");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{
                  std::int64_t{90}, std::string{"A"}, std::int64_t{60}, std::string{"B"},
                  std::string{"F"} }));
    // The operand form: CASE x WHEN v THEN r END.
    const Query simple = Select(Case(Col("status")).When(Int(1), Str("active")).End());
    EXPECT_EQ(Sql(simple), "SELECT CASE status WHEN $1 THEN $2 END");
}

TEST(FunctionTest, RowConstructor)
{
    const Query query = Select().Where(Row({Col("a"), Col("b")}) == Row({Int(1), Str("x")}));
    EXPECT_EQ(Sql(query), "SELECT WHERE (a, b) = ($1, $2)");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{ std::int64_t{1}, std::string{"x"} }));
}

TEST(FunctionTest, ArrayAndSubscript)
{
    EXPECT_EQ(Sql(Select(Array({ Int(1), Int(2), Int(3) }))),
              "SELECT ARRAY[$1, $2, $3]");
    const Query query = Select(Col("arr")[Int(1)]);
    EXPECT_EQ(Sql(query), "SELECT arr[$1]");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{ std::int64_t{1} }));
}

// ---- FROM-clause set-returning functions ----

TEST(FunctionTest, SetReturningFunctions)
{
    const Query seriesQuery = Select(Col("g")).From(FuncRef("generate_series", {1, 10}).As("g"));
    EXPECT_EQ(Sql(seriesQuery), "SELECT g FROM generate_series($1, $2) AS g");
    EXPECT_EQ(Params(seriesQuery), (std::vector<PgValue>{ std::int64_t{1}, std::int64_t{10} }));
    EXPECT_EQ(Sql(Select(Star())
                  .From(FuncRef("json_each", { Col("doc") })
                      .As("j", { "key", "value" }))),
              "SELECT * FROM json_each(doc) AS j (key, value)");
}

// ---- Complex, realistic queries ----

TEST(ComplexTest, ReportingQuery)
{
    const TableRef u = Table("users").As("u");
    const TableRef o = Table("orders").As("o");
    const Query query = Select(
                            u["name"],
                            Concat(u["name"], Str(" <vip>")).As("display"),
                            Count(o["id"]).As("order_count"),
                            Sum(o["total"]).As("total_spent"))
                        .From(u.LeftJoin(o).On(o["user_id"] == u["id"]))
                        .Where(u["active"] == Bool(true), u["age"] >= 18)
                        .GroupBy(u["name"])
                        .Having(Count(o["id"]) > 0)
                        .OrderBy(Col("total_spent").Desc().NullsLast())
                        .Limit(20)
                        .Offset(40);
    EXPECT_EQ(Sql(query),
              "SELECT u.name, u.name || $1 AS display, count(o.id) AS order_count, "
              "sum(o.total) AS total_spent "
              "FROM users AS u LEFT JOIN orders AS o ON o.user_id = u.id "
              "WHERE u.active = $2 AND u.age >= $3 "
              "GROUP BY u.name HAVING count(o.id) > $4 "
              "ORDER BY total_spent DESC NULLS LAST LIMIT 20 OFFSET 40 ROWS");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{
                  std::string{" <vip>"}, true, std::int64_t{18}, std::int64_t{0} }));
}

TEST(ComplexTest, PaginatedWithCte)
{
    const Query agg = Select("user_id"_col, Count("id"_col).As("cnt"))
                      .From("orders")
                      .GroupBy("user_id");
    const Query query = With(CommonTableExpr("agg", agg))
                        .Select("*")
                        .From("agg")
                        .Where("cnt"_col > Param(1))
                        .OrderBy("cnt"_col.Desc())
                        .FetchFirst(10).WithTies();
    EXPECT_EQ(Sql(query),
              "WITH agg AS (SELECT user_id, count(id) AS cnt FROM orders GROUP BY user_id) "
              "SELECT * FROM agg WHERE cnt > $1 ORDER BY cnt DESC FETCH FIRST 10 ROWS WITH TIES");
    // Param(n) is a manual placeholder, not an automatic parameter.
    EXPECT_TRUE(Params(query).empty());
}

TEST(ComplexTest, SetOpChain)
{
    const Query q1 = Select(Col("a")).From(Table("t1"));
    const Query q2 = Select(Col("a")).From(Table("t2"));
    const Query q3 = Select(Col("a")).From(Table("t3"));
    EXPECT_EQ(Sql(q1.UnionAll(q2).Intersect(q3)),
              "((SELECT a FROM t1) UNION ALL (SELECT a FROM t2)) INTERSECT (SELECT a FROM t3)");
}

TEST(ComplexTest, DynamicFilters)
{
    // Conditional clauses stay in the same stage type after the first Where.
    auto stage = Select("id", "name")
                 .From("users")
                 .Where("age"_col >= 18);
    stage = stage.Where("city"_col == Str("bj"));
    EXPECT_EQ(Sql(stage), "SELECT id, name FROM users WHERE age >= $1 AND city = $2");
    EXPECT_EQ(Params(stage.Build()), (std::vector<PgValue>{ std::int64_t{18}, std::string{"bj"} }));
}

TEST(ComplexTest, DerivedTableWithWindow)
{
    const Query ranked = Select(
                             Col("id"),
                             Raw("row_number() OVER w").As("rn"))
                         .From(Table("events"))
                         .Window("w", detail::WindowDef{}.Partition(Col("user_id")).Order(Col("ts").Desc()));
    const Query query = Select(Col("id"))
                        .From(SubQuery(ranked).As("r"))
                        .Where(Col("rn") <= 5);
    EXPECT_EQ(Sql(query),
              "SELECT id FROM (SELECT id, row_number() OVER w AS rn FROM events "
              "WINDOW w AS (PARTITION BY user_id ORDER BY ts DESC)) AS r WHERE rn <= $1");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{ std::int64_t{5} }));
}

// ---- Literal shorthand family ----

TEST(ShorthandTest, UserDefinedLiterals)
{
    // "_col" is a column reference, "_str" a value, "_tbl" a table.
    EXPECT_EQ(Sql(Select("a"_col, "b"_col).From("t"_tbl)),
              "SELECT a, b FROM t");
    const Query query = Select("a"_col).Where("a"_col == "O'Reilly"_str);
    EXPECT_EQ(Sql(query), "SELECT a WHERE a = $1");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{ std::string{"O'Reilly"} }));
}

TEST(ShorthandTest, BareStringPositions)
{
    // Bare strings convert in positions with unambiguous meaning: select
    // targets, FROM refs, GROUP/ORDER BY, IN items, PARTITION BY.
    const Query query = Select("id").From("users").Where("age"_col > 18, "city"_col == Str("bj"));
    EXPECT_EQ(Sql(query), "SELECT id FROM users WHERE age > $1 AND city = $2");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{ std::int64_t{18}, std::string{"bj"} }));
    // Operators and predicate methods need a class lhs: "_col".
    EXPECT_EQ(Sql(Select().Where(("a"_col + 1) > 2)),
              "SELECT WHERE a + $1 > $2");
    EXPECT_EQ(Sql(Select().Where("a"_col.Between(1, 5) && ("b"_col != "c"_col))),
              "SELECT WHERE a BETWEEN $1 AND $2 AND b <> c");
    // Table shorthand in joins; qualified columns via operator[].
    EXPECT_EQ(Sql(Select(Star()).From("a"_tbl.Join("b"_tbl).On("a"_tbl["x"] == "b"_tbl["x"]))),
              "SELECT * FROM a JOIN b ON a.x = b.x");
}

// ---- Function-literal family ----

TEST(ShorthandTest, FuncLiteral)
{
    // "_func" binds a name to a callable; bare strings are columns,
    // numbers convert, Str/_str are parameter values.
    EXPECT_EQ(Sql(Select("nullif"_func("a"_col, 0))), "SELECT nullif(a, $1)");
    EXPECT_EQ(Sql(Select("string_agg"_func("name", Str(", ")))),
              "SELECT string_agg(name, $1)");
    EXPECT_EQ(Sql(Select("coalesce"_func("nick"_col, "name"_col, Str("anon")))),
              "SELECT coalesce(nick, name, $1)");
    EXPECT_EQ(Sql(Select("now"_func())), "SELECT now()");
    EXPECT_EQ(Sql(Select("upper"_func("name"))), "SELECT upper(name)");
}

TEST(ShorthandTest, FuncLiteralOptions)
{
    // Aggregate modifiers chain on the callable before the argument list.
    EXPECT_EQ(Sql(Select("sum"_func.Distinct()("amount"_col))),
              "SELECT sum(DISTINCT amount)");
    EXPECT_EQ(Sql(Select("count"_func.Filter("paid"_col == Bool(true))("id"_col))),
              "SELECT count(id) FILTER (WHERE paid = $1)");
    EXPECT_EQ(Sql(Select("count"_func.Star()())), "SELECT count(*)");
    // A callable is a value: store it, reuse it.
    const FuncLiteral round2 = "round"_func;
    const Query query = Select(round2(Col("v"), 2));
    EXPECT_EQ(Sql(query), "SELECT round(v, $1)");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{ std::int64_t{2} }));
}
