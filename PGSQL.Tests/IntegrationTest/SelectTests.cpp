#include "TestSql.h"

using namespace PGSQL;
using namespace PGSQL::Literals;
using TestUtil::Sql;
using TestUtil::Params;

TEST(SelectTest, BasicSelect)
{
    // Bare strings in target/FROM positions are columns and tables;
    // operator forms use the "_col" literal (operators need a class lhs).
    const Query query = Select("id", "name")
                        .From("users")
                        .Where("age"_col > 18);
    EXPECT_EQ(Sql(query), "SELECT id, name FROM users WHERE age > $1");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{ std::int64_t{18} }));
}

TEST(SelectTest, EmptySelect)
{
    EXPECT_EQ(Sql(Select()), "SELECT");
}

TEST(SelectTest, DistinctVariants)
{
    EXPECT_EQ(Sql(Select(All, Col("a")).From(Table("t"))),
              "SELECT ALL a FROM t");
    EXPECT_EQ(Sql(Select(Distinct, Col("a")).From(Table("t"))),
              "SELECT DISTINCT a FROM t");
    EXPECT_EQ(Sql(Select(DistinctOn(Col("a") + Col("b")), "a", "b").From(Table("t"))),
              "SELECT DISTINCT ON (a + b) a, b FROM t");
}

TEST(SelectTest, TargetAlias)
{
    EXPECT_EQ(Sql(Select(Col("name").As("n")).From(Table("users"))),
              "SELECT name AS n FROM users");
}

TEST(SelectTest, TableOnlyStar)
{
    EXPECT_EQ(Sql(Select(Star()).From(Table("t").Only())),
              "SELECT * FROM ONLY t");
    EXPECT_EQ(Sql(Select(Star()).From(Table("t").InheritStar())),
              "SELECT * FROM t*");
}

TEST(SelectTest, TableAliasAndColumnAliases)
{
    EXPECT_EQ(Sql(Select(Star()).From(Table("users").As("u"))),
              "SELECT * FROM users AS u");
    EXPECT_EQ(Sql(Select(Star()).From(Table("users").As("u", { "a", "b" }))),
              "SELECT * FROM users AS u (a, b)");
}

TEST(SelectTest, TableSample)
{
    const Query query = Select(Star())
        .From(Table("t").As("x").TableSample("bernoulli", {Num(0.1)}).Repeatable(42));
    EXPECT_EQ(Sql(query), "SELECT * FROM t AS x TABLESAMPLE bernoulli($1) REPEATABLE ($2)");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{ 0.1, std::int64_t{42} }));
}

TEST(SelectTest, SubqueryAndLateral)
{
    const Query inner = Select(Col("a")).From(Table("t"));
    EXPECT_EQ(Sql(Select(Star()).From(SubQuery(inner).As("s"))),
              "SELECT * FROM (SELECT a FROM t) AS s");
    EXPECT_EQ(Sql(Select(Star()).From(SubQuery(inner).Lateral().As("s"))),
              "SELECT * FROM LATERAL (SELECT a FROM t) AS s");
}

TEST(SelectTest, FuncOrdinality)
{
    const Query query = Select(Star())
        .From(FuncRef("generate_series", {Int(1), Int(10)}).WithOrdinality().As("g"));
    EXPECT_EQ(Sql(query), "SELECT * FROM generate_series($1, $2) WITH ORDINALITY AS g");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{ std::int64_t{1}, std::int64_t{10} }));
}

TEST(SelectTest, FuncColumnDefs)
{
    EXPECT_EQ(Sql(Select(Star())
                  .From(FuncRef("unnest", { Col("arr") })
                      .ColumnDefs({ ColDef("x", "int"), ColDef("y", "text") }))),
              "SELECT * FROM unnest(arr) AS (x int, y text)");
    EXPECT_EQ(Sql(Select(Star())
                  .From(FuncRef("unnest", { Col("arr") })
                      .As("f")
                      .ColumnDefs({ ColDef("x", "int") }))),
              "SELECT * FROM unnest(arr) AS f (x int)");
}

TEST(SelectTest, RowsFrom)
{
    EXPECT_EQ(Sql(Select(Star())
                  .From(RowsFrom({ FuncRef("f1"), FuncRef("f2") }).WithOrdinality())),
              "SELECT * FROM ROWS FROM (f1(), f2()) WITH ORDINALITY");
}

TEST(SelectTest, JoinOn)
{
    const TableRef a = Table("a");
    const TableRef b = Table("b");
    EXPECT_EQ(Sql(Select(Star()).From(a.Join(b).On(a["id"] == b["a_id"]))),
              "SELECT * FROM a JOIN b ON a.id = b.a_id");
    EXPECT_EQ(Sql(Select(Star()).From(a.LeftJoin(b).On(a["id"] == b["a_id"]))),
              "SELECT * FROM a LEFT JOIN b ON a.id = b.a_id");
    EXPECT_EQ(Sql(Select(Star()).From(a.RightJoin(b).On(a["id"] == b["a_id"]))),
              "SELECT * FROM a RIGHT JOIN b ON a.id = b.a_id");
    EXPECT_EQ(Sql(Select(Star()).From(a.FullJoin(b).On(a["id"] == b["a_id"]))),
              "SELECT * FROM a FULL JOIN b ON a.id = b.a_id");
}

TEST(SelectTest, JoinUsingAndAlias)
{
    const TableRef a = Table("a");
    const TableRef b = Table("b");
    EXPECT_EQ(Sql(Select(Star()).From(a.Join(b).Using("id"))),
              "SELECT * FROM a JOIN b USING (id)");
    EXPECT_EQ(Sql(Select(Star()).From(a.Join(b).Using("id", "key"))),
              "SELECT * FROM a JOIN b USING (id, key)");
    EXPECT_EQ(Sql(Select(Star()).From(a.LeftJoin(b).UsingAs("j", "id"))),
              "SELECT * FROM a LEFT JOIN b USING (id) AS j");
}

TEST(SelectTest, NaturalAndCrossJoin)
{
    const TableRef a = Table("a");
    const TableRef b = Table("b");
    EXPECT_EQ(Sql(Select(Star()).From(a.CrossJoin(b))),
              "SELECT * FROM a CROSS JOIN b");
    EXPECT_EQ(Sql(Select(Star()).From(a.NaturalJoin(b))),
              "SELECT * FROM a NATURAL JOIN b");
    EXPECT_EQ(Sql(Select(Star()).From(a.NaturalLeftJoin(b))),
              "SELECT * FROM a NATURAL LEFT JOIN b");
    EXPECT_EQ(Sql(Select(Star()).From(a.NaturalRightJoin(b))),
              "SELECT * FROM a NATURAL RIGHT JOIN b");
    EXPECT_EQ(Sql(Select(Star()).From(a.NaturalFullJoin(b))),
              "SELECT * FROM a NATURAL FULL JOIN b");
}

TEST(SelectTest, NestedJoin)
{
    const TableRef a = Table("a");
    const TableRef b = Table("b");
    const TableRef c = Table("c");
    const Query query = Select(Star())
        .From(a.Join(b).On(a["id"] == b["id"]).LeftJoin(c).On(b["c_id"] == c["id"]));
    EXPECT_EQ(Sql(query), "SELECT * FROM a JOIN b ON a.id = b.id LEFT JOIN c ON b.c_id = c.id");
}

TEST(SelectTest, PrecedenceParens)
{
    EXPECT_EQ(Sql(Select((Col("a") + Col("b")) * Col("c"))),
              "SELECT (a + b) * c");
    EXPECT_EQ(Sql(Select(Col("a") * (Col("b") + Col("c")))),
              "SELECT a * (b + c)");
    EXPECT_EQ(Sql(Select(Col("a") + (Col("b") + Col("c")))),
              "SELECT a + (b + c)");
    EXPECT_EQ(Sql(Select((Col("a") + Col("b")) + Col("c"))),
              "SELECT a + b + c");
    EXPECT_EQ(Sql(Select((Col("a") == Col("b")) == Col("c"))),
              "SELECT (a = b) = c");
    EXPECT_EQ(Sql(Select(Col("a") < (Col("b") + Col("c")))),
              "SELECT a < b + c");
    EXPECT_EQ(Sql(Select().Where(And({ Col("a") == 1, Or({ Col("b") == 2, Col("c") == 3 }) }))),
              "SELECT WHERE a = $1 AND (b = $2 OR c = $3)");
    EXPECT_EQ(Sql(Select().Where(Not(And({ Col("a") == 1, Col("b") == 2 })))),
              "SELECT WHERE NOT (a = $1 AND b = $2)");
    EXPECT_EQ(Sql(Select().Where(Not(Col("a") == Col("b")))),
              "SELECT WHERE NOT a = b");
    EXPECT_EQ(Sql(Select().Where((Col("a") == Col("b")).IsNull())),
              "SELECT WHERE (a = b) IS NULL");
    EXPECT_EQ(Sql(Select(-(-Col("x")))),
              "SELECT - (- x)");
}

TEST(SelectTest, GroupByVariants)
{
    EXPECT_EQ(Sql(Select(Col("a"), Count(Col("b"))).From(Table("t")).GroupBy("a")),
              "SELECT a, count(b) FROM t GROUP BY a");
    EXPECT_EQ(Sql(Select(Col("a")).From(Table("t")).GroupBy(EmptyGrouping())),
              "SELECT a FROM t GROUP BY ()");
    EXPECT_EQ(Sql(Select(Col("a")).From(Table("t")).GroupBy(GroupedList({ Col("a"), Col("b") }))),
              "SELECT a FROM t GROUP BY (a, b)");
    EXPECT_EQ(Sql(Select(Col("a")).From(Table("t"))
                  .GroupBy(Rollup({ Col("a"), Col("b") }), Cube({ Col("c") }))),
              "SELECT a FROM t GROUP BY ROLLUP(a, b), CUBE(c)");
    EXPECT_EQ(Sql(Select(Col("a")).From(Table("t"))
                  .GroupByDistinct(GroupingSets({ EmptyGrouping(), Grouping(Col("a")) }))),
              "SELECT a FROM t GROUP BY DISTINCT GROUPING SETS((), a)");
    EXPECT_EQ(Sql(Select(Col("a")).From(Table("t")).GroupByAll(Col("a"))),
              "SELECT a FROM t GROUP BY ALL a");
}

TEST(SelectTest, Having)
{
    const Query query = Select(Col("a"), Count(Col("b")))
                        .From(Table("t"))
                        .GroupBy(Col("a"))
                        .Having(Count(Col("b")) > 5);
    EXPECT_EQ(Sql(query), "SELECT a, count(b) FROM t GROUP BY a HAVING count(b) > $1");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{ std::int64_t{5} }));
}

TEST(SelectTest, WindowFrame)
{
    const Query query = Select(Col("s"), Raw("sum(s) OVER w"))
                        .From(Table("t"))
                        .Window("w", detail::WindowDef{}
                                     .Partition("d")
                                     .Order(Col("s").Asc())
                                     .Frame(RowsBetween(UnboundedPreceding, CurrentRowBound).ExcludeTies()));
    EXPECT_EQ(Sql(query), "SELECT s, sum(s) OVER w FROM t WINDOW w AS "
              "(PARTITION BY d ORDER BY s ASC ROWS BETWEEN UNBOUNDED PRECEDING AND CURRENT ROW EXCLUDE TIES)");
}

TEST(SelectTest, WindowShortForms)
{
    const Query query = Select(Star())
                        .Window("a", detail::WindowDef{})
                        .Window("b", detail::WindowDef{}.Frame(Rows(Preceding(3)).ExcludeNoOthers()))
                        .Window("c", detail::WindowDef{}.Frame(GroupsBetween(CurrentRowBound, Following(2))));
    EXPECT_EQ(Sql(query), "SELECT * WINDOW a AS (), b AS (ROWS 3 PRECEDING EXCLUDE NO OTHERS), "
              "c AS (GROUPS BETWEEN CURRENT ROW AND 2 FOLLOWING)");
}

TEST(SelectTest, SetOps)
{
    const auto left = Select(Col("x")).From(Table("t1"));
    const Query right = Select(Col("y")).From(Table("t2"));
    EXPECT_EQ(Sql(left.Union(right)), "(SELECT x FROM t1) UNION (SELECT y FROM t2)");
    EXPECT_EQ(Sql(left.UnionAll(right)), "(SELECT x FROM t1) UNION ALL (SELECT y FROM t2)");
    EXPECT_EQ(Sql(left.UnionDistinct(right)), "(SELECT x FROM t1) UNION DISTINCT (SELECT y FROM t2)");
    EXPECT_EQ(Sql(left.Intersect(right)), "(SELECT x FROM t1) INTERSECT (SELECT y FROM t2)");
    EXPECT_EQ(Sql(left.ExceptAll(right)), "(SELECT x FROM t1) EXCEPT ALL (SELECT y FROM t2)");
    EXPECT_EQ(Sql(left.Union(right).OrderBy({ Col("x").Asc() }).Limit(10)),
              "(SELECT x FROM t1) UNION (SELECT y FROM t2) ORDER BY x ASC LIMIT 10");
}

TEST(SelectTest, OrderVariants)
{
    const Query query = Select(Star())
                        .From(Table("t"))
                        .OrderBy(
                            "a"_col.Asc().NullsLast(),
                            "b"_col.Desc().NullsFirst(),
                            Col("c").Using(">"),
                            "d");
    EXPECT_EQ(Sql(query), "SELECT * FROM t ORDER BY a ASC NULLS LAST, b DESC NULLS FIRST, c USING >, d");
}

TEST(SelectTest, LimitOffsetFetch)
{
    const auto base = Select(Star()).From(Table("t"));
    EXPECT_EQ(Sql(base.Limit(10)), "SELECT * FROM t LIMIT 10");
    EXPECT_EQ(Sql(base.LimitAll()), "SELECT * FROM t LIMIT ALL");
    EXPECT_EQ(Sql(base.Limit(10).Offset(5)), "SELECT * FROM t LIMIT 10 OFFSET 5 ROWS");
    EXPECT_EQ(Sql(base.OrderBy(Col("a")).FetchNext(3).WithTies()),
              "SELECT * FROM t ORDER BY a FETCH NEXT 3 ROWS WITH TIES");
    EXPECT_EQ(Sql(base.FetchFirst().Row()), "SELECT * FROM t FETCH FIRST ROW ONLY");
    EXPECT_EQ(Sql(base.Offset(2).FetchFirst(1)), "SELECT * FROM t OFFSET 2 ROWS FETCH FIRST 1 ROWS ONLY");
}

TEST(SelectTest, Locking)
{
    const auto base = Select(Star()).From(Table("t"));
    EXPECT_EQ(Sql(base.ForUpdate()), "SELECT * FROM t FOR UPDATE");
    EXPECT_EQ(Sql(base.ForUpdate().Of("t").NoWait()), "SELECT * FROM t FOR UPDATE OF t NOWAIT");
    EXPECT_EQ(Sql(base.ForUpdate().Of("a").SkipLocked().ForKeyShare()),
              "SELECT * FROM t FOR UPDATE OF a SKIP LOCKED FOR KEY SHARE");
    EXPECT_EQ(Sql(base.ForNoKeyUpdate()), "SELECT * FROM t FOR NO KEY UPDATE");
    EXPECT_EQ(Sql(base.ForShare()), "SELECT * FROM t FOR SHARE");
}

TEST(SelectTest, CteBasic)
{
    const Query inner = Select("id").From("t");
    EXPECT_EQ(Sql(With(CommonTableExpr("c", inner)).Select(Star()).From("c")),
              "WITH c AS (SELECT id FROM t) SELECT * FROM c");
    EXPECT_EQ(Sql(With(CommonTableExpr("a", inner)).With(CommonTableExpr("b", inner)).Select(Star())),
              "WITH a AS (SELECT id FROM t), b AS (SELECT id FROM t) SELECT *");
    EXPECT_EQ(Sql(With(CommonTableExpr("c", { "x", "y" }, inner).Materialized()).Select(Star())),
              "WITH c (x, y) AS MATERIALIZED (SELECT id FROM t) SELECT *");
    EXPECT_EQ(Sql(With(CommonTableExpr("c", inner).NotMaterialized()).Select(Star())),
              "WITH c AS NOT MATERIALIZED (SELECT id FROM t) SELECT *");
}

TEST(SelectTest, CteSearchAndCycle)
{
    const Query inner = Select("id").From("t");
    const Query query = WithRecursive(CommonTableExpr("c", inner)
                                      .SearchDepthFirstBy("ord", "id")
                                      .Cycle({"id"}, "is_cycle", Bool(true), Bool(false), "path"))
                        .Select(Star())
                        .From("c");
    EXPECT_EQ(Sql(query), "WITH RECURSIVE c AS (SELECT id FROM t) "
              "SEARCH DEPTH FIRST BY id SET ord "
              "CYCLE id SET is_cycle TO true DEFAULT false USING path "
              "SELECT * FROM c");
    // Cycle mark values are grammar constants: inline, not parameters.
    EXPECT_TRUE(Params(query).empty());
}

TEST(SelectTest, TableForm)
{
    EXPECT_EQ(Sql(TableStmt("t")), "TABLE t");
    EXPECT_EQ(Sql(TableStmt("t").Only()), "TABLE ONLY t");
    EXPECT_EQ(Sql(TableStmt("t").InheritStar()), "TABLE t*");
    EXPECT_EQ(Sql(TableStmt("t").OrderBy(Col("a").Desc()).Limit(3)),
              "TABLE t ORDER BY a DESC LIMIT 3");
}

TEST(SelectTest, Param)
{
    // Param(n) is a manual placeholder: it renders as-is and does not
    // participate in the automatic parameter collection.
    const Query query = Select(Star()).From(Table("t")).Where(Col("a") == Param(1));
    EXPECT_EQ(Sql(query), "SELECT * FROM t WHERE a = $1");
    EXPECT_TRUE(Params(query).empty());
}

TEST(SelectTest, IdentifierQuoting)
{
    EXPECT_EQ(Sql(Select(Col("user"))), "SELECT \"user\"");
    EXPECT_EQ(Sql(Select(Col("User"))), "SELECT \"User\"");
    EXPECT_EQ(Sql(Select(Col({ "a", "select" }))), "SELECT a.\"select\"");
    EXPECT_EQ(Sql(Select(Col("a.*"))), "SELECT a.*");
    EXPECT_EQ(Sql(Select(Star()).From(Table("my table"))),
              "SELECT * FROM \"my table\"");
    // A value never needs quoting: it becomes a $n parameter instead.
    const Query query = Select(Str("O'Reilly"));
    EXPECT_EQ(Sql(query), "SELECT $1");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{ std::string{"O'Reilly"} }));
}

TEST(SelectTest, Cast)
{
    EXPECT_EQ(Sql(Select(Col("x").Cast("int"))), "SELECT x::int");
    EXPECT_EQ(Sql(Select(Col("x").Cast("int").Cast("text"))), "SELECT x::int::text");
    EXPECT_EQ(Sql(Select((Col("a") == Col("b")).Cast("bool"))), "SELECT (a = b)::bool");
}

TEST(SelectTest, AggregateDistinctFilter)
{
    FuncOptions distinct;
    distinct.Distinct = true;
    EXPECT_EQ(Sql(Select(Count(Col("a"), distinct))),
              "SELECT count(DISTINCT a)");
    EXPECT_EQ(Sql(Select(CountStar())), "SELECT count(*)");
    FuncOptions filter;
    filter.Filter = Col("x") > 0;
    const Query query = Select(Sum(Col("v"), filter));
    EXPECT_EQ(Sql(query), "SELECT sum(v) FILTER (WHERE x > $1)");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{ std::int64_t{0} }));
}

TEST(SelectTest, PredicateMethods)
{
    EXPECT_EQ(Sql(Select().Where("a"_col.Between(1, 5))),
              "SELECT WHERE a BETWEEN $1 AND $2");
    EXPECT_EQ(Sql(Select().Where(Col("a").NotBetween(1, 5))),
              "SELECT WHERE a NOT BETWEEN $1 AND $2");
    const Query inQuery = Select().Where("a"_col.In(1, Str("x")));
    EXPECT_EQ(Sql(inQuery), "SELECT WHERE a IN ($1, $2)");
    EXPECT_EQ(Params(inQuery), (std::vector<PgValue>{ std::int64_t{1}, std::string{"x"} }));
    EXPECT_EQ(Sql(Select().Where("a"_col.NotIn(1))),
              "SELECT WHERE a NOT IN ($1)");
    // Bare strings in the IN list are column references; Str is a value.
    EXPECT_EQ(Sql(Select().Where(Col("a").In("b", Str("s")))),
              "SELECT WHERE a IN (b, $1)");
    const Query likeQuery = Select().Where(Col("n").Like("%a%"));
    EXPECT_EQ(Sql(likeQuery), "SELECT WHERE n LIKE $1");
    EXPECT_EQ(Params(likeQuery), (std::vector<PgValue>{ std::string{"%a%"} }));
    EXPECT_EQ(Sql(Select().Where(Col("n").NotILike("%a%"))),
              "SELECT WHERE n NOT ILIKE $1");
    EXPECT_EQ(Sql(Select().Where(Col("n").SimilarTo("a(b|c)%"))),
              "SELECT WHERE n SIMILAR TO $1");
    EXPECT_EQ(Sql(Select().Where(Col("n").NotSimilarTo("a%"))),
              "SELECT WHERE n NOT SIMILAR TO $1");
    // A pattern can also be any expression.
    EXPECT_EQ(Sql(Select().Where(Col("n").Like(Col("pat")))),
              "SELECT WHERE n LIKE pat");
    EXPECT_EQ(Sql(Select().Where(Col("d").IsNull())),
              "SELECT WHERE d IS NULL");
    EXPECT_EQ(Sql(Select().Where(Col("d").IsNotNull())),
              "SELECT WHERE d IS NOT NULL");
}

TEST(SelectTest, WhereCombinesWithAnd)
{
    const Query query = Select(Star())
                        .From("t")
                        .Where("a"_col == 1)
                        .Where("b"_col == 2);
    EXPECT_EQ(Sql(query), "SELECT * FROM t WHERE a = $1 AND b = $2");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{ std::int64_t{1}, std::int64_t{2} }));
    EXPECT_EQ(Sql(Select(Star()).From(Table("t")).Where(Col("a") == 1, Col("b") == 2)),
              "SELECT * FROM t WHERE a = $1 AND b = $2");
}

TEST(SelectTest, ImmutableQueryReuse)
{
    const Query base = Select(Col("a")).From(Table("t"));
    const Query limited = base.Limit(5);
    EXPECT_EQ(Sql(base), "SELECT a FROM t");
    EXPECT_EQ(Sql(limited), "SELECT a FROM t LIMIT 5");
}

// ---- Boolean test predicates ----

TEST(SelectTest, BooleanTests)
{
    EXPECT_EQ(Sql(Select().Where(Col("active").IsTrue())),
              "SELECT WHERE active IS TRUE");
    EXPECT_EQ(Sql(Select().Where(Col("active").IsNotTrue())),
              "SELECT WHERE active IS NOT TRUE");
    EXPECT_EQ(Sql(Select().Where(Col("active").IsFalse())),
              "SELECT WHERE active IS FALSE");
    EXPECT_EQ(Sql(Select().Where(Col("active").IsNotFalse())),
              "SELECT WHERE active IS NOT FALSE");
    EXPECT_EQ(Sql(Select().Where(Col("deleted").IsUnknown())),
              "SELECT WHERE deleted IS UNKNOWN");
    EXPECT_EQ(Sql(Select().Where(Col("deleted").IsNotUnknown())),
              "SELECT WHERE deleted IS NOT UNKNOWN");
}

TEST(SelectTest, DistinctFrom)
{
    EXPECT_EQ(Sql(Select().Where(Col("a").IsDistinctFrom(Col("b")))),
              "SELECT WHERE a IS DISTINCT FROM b");
    EXPECT_EQ(Sql(Select().Where(Col("a").IsNotDistinctFrom(Null()))),
              "SELECT WHERE a IS NOT DISTINCT FROM NULL");
}

// ---- Subquery predicates ----

TEST(SelectTest, InSubquery)
{
    const Query inner = Select("id").From("orders").Where("total"_col > 100);
    const Query query = Select("name").From("users").Where("id"_col.In(inner));
    EXPECT_EQ(Sql(query), "SELECT name FROM users WHERE id IN (SELECT id FROM orders WHERE total > $1)");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{ std::int64_t{100} }));
    EXPECT_EQ(Sql(Select().Where("id"_col.NotIn(inner))),
              "SELECT WHERE id NOT IN (SELECT id FROM orders WHERE total > $1)");
}

TEST(SelectTest, ExistsSubquery)
{
    const Query inner = Select()
                        .From("orders")
                        .Where(Col("orders.user_id") == Col("users.id"));
    EXPECT_EQ(Sql(Select(Star()).From("users").Where(Exists(inner))),
              "SELECT * FROM users WHERE EXISTS (SELECT FROM orders WHERE orders.user_id = users.id)");
}

TEST(SelectTest, AnyAllSubquery)
{
    const Query inner = Select(Col("price")).From(Table("products"));
    EXPECT_EQ(Sql(Select().Where(Col("price") == AnyOf(inner))),
              "SELECT WHERE price = ANY (SELECT price FROM products)");
    EXPECT_EQ(Sql(Select().Where(Col("price") < AllOf(inner))),
              "SELECT WHERE price < ALL (SELECT price FROM products)");
    // The expression form wraps an array operand.
    const Query query = Select().Where(Col("id") == AnyOf(Array({Int(1), Int(2)})));
    EXPECT_EQ(Sql(query), "SELECT WHERE id = ANY (ARRAY[$1, $2])");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{ std::int64_t{1}, std::int64_t{2} }));
}

// ---- Window calls ----

TEST(SelectTest, OverNamedWindow)
{
    const Query query = Select(Col("s"), Sum(Col("s")).Over("w"))
                        .From(Table("t"))
                        .Window("w", detail::WindowDef{}.Partition("d"));
    EXPECT_EQ(Sql(query), "SELECT s, sum(s) OVER w FROM t WINDOW w AS (PARTITION BY d)");
}

TEST(SelectTest, OverInlineWindow)
{
    const Query query = Select(Sum(Col("v")).Over(detail::WindowDef{}
                                                  .Partition("d")
                                                  .Order(Col("ts").Desc())
                                                  .Frame(RowsBetween(UnboundedPreceding, CurrentRowBound))));
    EXPECT_EQ(Sql(query), "SELECT sum(v) OVER (PARTITION BY d ORDER BY ts DESC "
              "ROWS BETWEEN UNBOUNDED PRECEDING AND CURRENT ROW)");
}

// ---- Aggregate FILTER as an expression modifier ----

TEST(SelectTest, ExpressionFilter)
{
    const Query query = Select(Sum(Col("v")).Filter(Col("p") > 0));
    EXPECT_EQ(Sql(query), "SELECT sum(v) FILTER (WHERE p > $1)");
    EXPECT_EQ(Params(query), (std::vector<PgValue>{ std::int64_t{0} }));
}
