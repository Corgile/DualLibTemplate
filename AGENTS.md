# AGENTS.md — PGSQL

给在本仓库工作的 AI 编码代理的指引。以下内容全部来自仓库文件以及开发机上的实际构建，没有任何臆测。

## 项目概览

PGSQL 是一个**面向 Windows 的原生 C++17 库**。项目文件中的 `Keyword` 写明了它的定位：*"SQL builder for PostgreSQL"*——一个构建 SQL 语句的库，不是数据库驱动。它**不**链接 libpq 或任何其他 PostgreSQL 客户端库，也没有第三方运行时依赖。

项目处于早期阶段，但已经有一个可用的 SELECT 语句 builder：

- 公开 API：`PGSQL::Version()`（`PGSQL/include/PGSQL/Version.h`）和 SELECT builder——`Expression.h`（表达式）、`Query.h`（查询 builder、CTE、集合运算、锁），唯一导出函数是 `PGSQL::Render(const Query&)`，返回 `SqlText`（`PGSQL/include/PGSQL/Query.h`）。
- API 形态（v4）：PascalCase 骨架 `Select(...).From(...).Where(...)`，子句参数全部是**可变参数列表**，尽可能摊平嵌套。核心写法原则：
  - **谓词是表达式的方法**：`Col("age").Between(18, 30)`、`Col("name").Like("A%")`、`"id"_col.In(1, 2, 3)`、`.IsNull()`、`.Cast("text")`——没有同名的自由函数，避免两套写法。
  - **WITH 是入口**（符合文法语序）：`With(cte).With(cte2).Select(...)`、`WithRecursive(cte).Select(...)`；`Select` 上没有 `.With()` 方法，调用顺序由类型锁死。
  - **裸字符串便捷**（`detail::ToExpr` 规则）：语义无歧义的位置直接接字符串——select target（`Select("id","name")`）、FROM（`.From("users")`、`a.Join("b")`）、`.GroupBy("a")`、`.OrderBy("d")`、`.In(...)`、`.Partition(...)`、`.DistinctOn(...)`——字符串一律解释为**列/表引用**。
  - **运算符需要类类型 lhs**（C++ 语言限制，两侧都是内置类型时用户定义运算符不参与重载决议）：`"age"_col > 18`。右值字符串**必须**显式 `Str(...)` 或 `"..."_str`（`Expr` 没有字符串构造函数，这正是防歧义/防注入点：`'O'Reilly'` 永远不可能被渲染成标识符）。
  - **UDL**（`namespace PGSQL::Literals`）：`"col"_col` 列、`"txt"_str` 字符串字面量、`"t"_tbl` 表引用、`"nullif"_func(a, b)` 绑定函数名的可调用对象（`FuncLiteral`，可存成值复用），聚合修饰链式：`"sum"_func.Distinct()(x)`、`"count"_func.Filter(cond)(x)`、`"count"_func.Star()()`。
  - **命名函数 vs `_func` 兜底**：常用函数直接提供命名 callable（渲染小写 SQL 名），没提供的用 `"name"_func(...)`。已提供（`Expression.h` "Common SQL functions" 区域）：条件 `Coalesce/Nullif/Greatest/Least`；字符串 `Upper/Lower/Length/Substring/Trim/Replace/SplitPart/StartsWith/Lpad/Rpad/Repeat/ConcatWs`；数学 `Abs/Round/Power/Sqrt/Mod/Floor/Ceil/Exp/Ln/Log/Random`；日期时间 `Now/Age/DateTrunc/DatePart/ToChar/ToDate/ToTimestamp/ToNumber`；聚合 `Count/Sum/Avg/Min/Max/CountStar/StringAgg/ArrayAgg/BoolAnd/BoolOr/Every`；数组 `Cardinality`。聚合都带 `FuncOptions` 尾参（DISTINCT/FILTER/星号）。**字符串语义参数**（`DateTrunc("day", ...)`、`Replace(x, "a", "b")`、`ToChar(x, "YYYY-MM-DD")` 这类 SQL 里就是字面量的参数）有 `const char*` 特化重载自动加引号，想传列引用用 `Col/_col` 的 Expr 重载——否则按通用规则裸字符串会被当列。
  - 数字隐式转换（`Expr(int64_t)/Expr(int)/Expr(double)` 非 explicit）；`TableRef::operator[]` 取限定列（`u["name"]`）；JOIN 是 `TableRef` 的方法（`u.LeftJoin(o).On(...)`）；`Expr::As/Asc/Desc/NullsLast()` 直接构造 Target/OrderItem。
- **type-state 编译期强制子句顺序**：`SelectStage : FromStage : WhereStage : GroupByStage : HavingStage : WindowStage : TailStage` 继承链，每层只暴露本层及后续子句方法（同一层重复调用是追加语义，如 `.Where(a).Where(b)` 合成 AND）。`TailStage` 含 OrderBy/Limit/Offset/Fetch、ForXxx 锁和 9 个集合运算方法。`WithStage` 是 WITH 入口阶段，只暴露 `.With(...)`（追加 CTE）和 `.Select(...)`（进入 SELECT 链）。阶段是零开销薄包装，全部状态在 `detail::QueryNode`，方法 copy-mutate-return。
- `PGSQL/include/PGSQL/PGSQL.h` 是总头文件，汇入全部公开头。
- `PGSQL/include/PGSQL/detail/Text.h` 是标识符/字面量渲染的内部 helper（公开头内、detail 命名空间）。
- builder 是 header-only 的值类型（内部可用 STL），不可变节点树在 `detail` 命名空间；渲染只发生在 `PGSQL/source/` 的两个 .cpp（`Expression.cpp`、`Query.cpp`），`source/Internal.h` 是它们之间的私有桥接头文件。
- 测试在 `PGSQL.Tests/IntegrationTest/`：`IntegrationTest.cpp` 冒烟测试；`TestSql.h` 提供 `TestUtil::Sql()` helper（渲染 + libpg_query 校验，见下文）；`SelectTests.cpp` 覆盖 SELECT 文法主干（DISTINCT、JOIN、GROUP BY 族、WINDOW、CTE、集合运算、锁等）；`FunctionTests.cpp` 按**族系**覆盖常用函数与复杂组合查询——`FunctionTest`（字符串拼接 `||` 与字符串函数、聚合及 DISTINCT/FILTER、条件函数、数学函数、日期时间、FROM 集合返回函数）和 `ComplexTest`（报表查询、CTE 分页、集合运算链、动态过滤、派生表 + 窗口）。

## 技术栈与工具链

| 项目 | 值 |
|---|---|
| 语言 | C++17（`stdcpp17`），仅 MSVC，仅 64 位（只有 `x64` 平台） |
| IDE / 编译器 | Visual Studio 2026（VS 18，`PlatformToolset=v145`），MSVC 14.52，Windows SDK `10.0.28000.0` |
| 构建系统 | 基于 `PGSQL.slnx` 的 MSBuild（XML 解决方案格式，需要 MSBuild 17.13+） |
| 测试框架 | Google Test 1.18.0，通过 **vcpkg classic 模式**（`%VCPKG_HOME%`） |
| CRT | 动态 CRT（Debug `/MDd`，Release `/MD`）——必须与 vcpkg 二进制一致 |
| CI / 打包 | 无。没有流水线、安装程序、NuGet/vcpkg export |

MSBuild **不在**普通 shell 的 `PATH` 里。请使用 *VS 2026 的 Developer Command Prompt / Developer PowerShell*，或者直接用完整路径（本机 vswhere 找到的是 `D:\Productivity\Microsoft\VisualStudio\18\Professional\MSBuild\Current\Bin\amd64\MSBuild.exe`）。


## 仓库结构

```
PGSQL.slnx                       解决方案：PGSQL.DLL、PGSQL.LIB，文件夹 /PGSQL.Tests/ -> IntegrationTest
PGSQL/
  PGSQL.Library.props            两个库项目共用的编译设置 + 唯一的源文件清单
  PGSQL.DLL.vcxproj(+.filters)   动态库 -> Build\Target\<plat>\<cfg>\DLL\PGSQL.dll + PGSQL.lib
  PGSQL.LIB.vcxproj(+.filters)   静态库 -> Build\Target\<plat>\<cfg>\LIB\PGSQL.lib
  include/PGSQL/                 公开头文件（include 根是 PGSQL/include；用 <PGSQL/Name.h> 引用）
    PGSQL.h                      总头文件（汇入全部公开头）
    Export.h                     PGSQL_API 导出/导入宏
    Version.h                    PGSQL::Version()
    Expression.h                 表达式 builder（运算符重载、函数、CAST、BETWEEN/IN/LIKE 等）
    Query.h                      查询 builder（SELECT 全部子句、TABLE 形式、CTE、集合运算、锁）
    detail/Text.h                标识符/字面量渲染 helper（detail 命名空间）
  source/                        私有 .cpp（Version.cpp、Expression.cpp、Query.cpp）+ 私有桥接头 Internal.h
PGSQL.Tests/
  PGSQL.Tests.props              所有测试项目共用的设置（gtest、PGSQLLink 开关）
  IntegrationTest/
    IntegrationTest.vcxproj(+.filters)
    IntegrationTest.cpp          Google Test 冒烟测试
    TestSql.h                    TestUtil::Sql()：渲染 + libpg_query 校验的统一入口
    SelectTests.cpp              SELECT 文法主干的精确 SQL 断言测试
    FunctionTests.cpp            函数族系（FunctionTest）与复杂组合（ComplexTest）测试
  libpg_query-18.1.0/            预编译的 PostgreSQL 解析器（见下方"依赖"一节）
    include/pg_query.h           C API 头文件
    lib/pg_query.lib             x64 MSVC 静态库（/MT 编译）
Build/                           已 gitignore 的构建输出（Intermediates\ 和 Target\）
.gitignore
```

`Build/` 可随时丢弃：删掉它就是完整清理。

## 项目之间的关系

**一个库、两种构建。** `PGSQL.DLL.vcxproj` 与 `PGSQL.LIB.vcxproj` 编译完全相同的源文件（清单在 `PGSQL/PGSQL.Library.props`），编译选项也相同；仅在配置类型、输出目录和一个预处理宏上有区别：

| 项目 | `ConfigurationType` | 宏 | 输出 |
|---|---|---|---|
| `PGSQL.DLL` | `DynamicLibrary` | `PGSQL_EXPORTS` | `DLL\PGSQL.dll`、`DLL\PGSQL.lib`（导入库）、`DLL\PGSQL.pdb` |
| `PGSQL.LIB` | `StaticLibrary` | `PGSQL_STATIC` | `LIB\PGSQL.lib`、`LIB\PGSQL.pdb` |

两者 `TargetName` 都是 `PGSQL`，所以导入库和静态库**都叫 `PGSQL.lib`**，仅靠 `DLL\` 和 `LIB\` 两个输出目录区分——绝不能合并这两个目录。两个项目之间没有 `ProjectReference`，由解决方案一起构建。

**导出宏（`PGSQL/include/PGSQL/Export.h`）**——三态开关：

- 定义了 `PGSQL_STATIC` -> `PGSQL_API` 为空（构建或使用静态库）
- 定义了 `PGSQL_EXPORTS` -> `__declspec(dllexport)`（构建 DLL）
- 都未定义 -> `__declspec(dllimport)`（使用 DLL；消费者的默认状态）

规则：头文件里声明的每个公开符号都加 `PGSQL_API`（见 `Version.h`）；`.cpp` 里的定义不重复加。

**测试链接模式开关（`PGSQLLink`）。** 每个测试项目都导入 `PGSQL.Tests/PGSQL.Tests.props`，由它决定测试使用哪种形态的库：

- `PGSQLLink=Shared`（**默认**）——引用 `PGSQL.DLL.vcxproj`，并把 `PGSQL.dll` + `PGSQL.pdb` 拷到测试可执行文件旁。
- `PGSQLLink=Static`——引用 `PGSQL.LIB.vcxproj`，并为测试编译定义 `PGSQL_STATIC`。

切换模式是安全的：切到 `Static` 时增量构建会删除测试输出目录中残留的 `PGSQL.dll`，切回时重新拷贝。

## 构建命令

在仓库根目录执行。始终通过 `PGSQL.slnx` 构建：所有输出路径都以 `$(SolutionDir)` 为根，它只在解决方案构建时有定义。

```bat
:: Debug，测试链接 DLL（默认）
msbuild PGSQL.slnx -p:Configuration=Debug   -p:Platform=x64 -m -v:m -nologo

:: Debug，测试链接静态库
msbuild PGSQL.slnx -p:Configuration=Debug   -p:Platform=x64 -p:PGSQLLink=Static -m -v:m -nologo

:: Release
msbuild PGSQL.slnx -p:Configuration=Release -p:Platform=x64 -m -v:m -nologo
```

- `-t:Rebuild` 完整重建，`-t:Clean` 清理，`-v:n` 普通详细度。
- 输出到 `Build\Target\<Platform>\<Configuration>\{DLL,LIB,Tests}\`；中间 `.obj` 在 `Build\Intermediates\<Platform>\<Configuration>\<ProjectName>\`。
- 以上三条命令都在开发机（VS 18 Professional）上实际执行成功过，各自产出了 `PGSQL.dll`、`PGSQL.lib` 和通过测试的 `IntegrationTest.exe`。

## 运行测试

没有 CTest/VSTest 接线、测试适配器或 CI 任务——直接运行 `gtest_main` 生成的可执行文件：

```bat
Build\Target\x64\Debug\Tests\IntegrationTest.exe
Build\Target\x64\Debug\Tests\IntegrationTest.exe --gtest_list_tests
Build\Target\x64\Debug\Tests\IntegrationTest.exe --gtest_filter=SmokeTest.*
```

标准 Google Test 命令行参数都可用。失败时退出码非零，可直接把可执行文件当作测试步骤。

`Shared` 模式下 `Tests\` 目录包含 `IntegrationTest.exe`、`PGSQL.dll`、`gtest.dll`、`gtest_main.dll`；`Static` 模式下没有 `PGSQL.dll`。gtest 的 DLL 由 vcpkg 的 applocal 步骤从 `%VCPKG_HOME%\installed\x64-windows\{,debug\}bin` 拷贝。

## 依赖（vcpkg classic 模式）——gtest 的路径从哪来

**结论：gtest 的 include / lib 路径不写在任何项目文件里，而是 vcpkg 的用户级 MSBuild 集成在构建时自动注入的。** 完整链条：

1. VS 工具集自带的钩子（对本机所有 C++ 项目生效）：`MSBuild\Microsoft\VC\v180\Microsoft.Cpp.Common.props:272` 把 `VCLibPackagePath` 设为 `$(LOCALAPPDATA)\vcpkg\vcpkg.user`，`:275` 导入 `$(VCLibPackagePath).props`；`Microsoft.CppCommon.targets:2792` 以同样方式导入 `.targets`。
2. `vcpkg integrate install` 生成两个转发文件 `%LOCALAPPDATA%\vcpkg\vcpkg.user.props` / `.targets`，分别 `Import` `%VCPKG_HOME%\scripts\buildsystems\msbuild\vcpkg.props` 和 `vcpkg.targets`。
3. `vcpkg.props:30` 按文件自身位置推导 `VcpkgRoot=%VCPKG_HOME%\`。它**不读 `VCPKG_ROOT` 环境变量**——本机该变量指向 VS 自带的 vcpkg，是错配值，但因为路径从文件位置推导，所以没有影响。
4. `vcpkg.targets` 真正注入：`:98` Debug 下 `_ZVcpkgConfigSubdir=debug\`、Release 为空；`:117/:121` 向 `AdditionalLibraryDirectories` 追加 `installed\x64-windows\{debug\}lib` 和 `…\lib\manual-link`；`:124/:127` 向 `AdditionalIncludeDirectories` 追加 `installed\x64-windows\include`。都以 `%(Xxx)` 前缀追加，与项目自身设置合并而非覆盖。

最终落地：头文件 `%VCPKG_HOME%\installed\x64-windows\include\gtest\`；库 `…\{,debug\}lib\gtest.lib`，`gtest_main.lib` 在 `{,debug\}lib\manual-link\`。

项目文件里显式写的只有库名：`PGSQL.Tests/PGSQL.Tests.props` 中的 `VcpkgAutoLink=false` 和 `<AdditionalDependencies>` 里的 `gtest.lib;gtest_main.lib`。

**为什么关掉自动链接**：`vcpkg.targets:120` 的自动链接会把 `lib\*.lib` 通配全部塞进来，字母序下 `gmock.lib` 排在 `gtest.lib` 前面；`gmock.dll` 内嵌并导出一份 gtest，`TEST` 宏会把用例注册进 gmock 的注册表，而 `gtest_main.dll` 跑的是 gtest 的注册表——结果是 0 个测试。

**推论**：

- 这是机器级集成。新增测试项目只要导入 `PGSQL.Tests.props` 就自动有 gtest，不需要再配路径。
- 换机器或 CI 需要 `vcpkg integrate install`；设置环境变量 `VCPkgLocalAppDataDisabled` 会关闭集成，测试随即编译失败。
- 想亲眼看注入的值：`msbuild <某个.vcxproj> -pp:out.xml`，在 `out.xml` 里搜 `installed\x64-windows`。

其它约束：

- **没有 `vcpkg.json` manifest**。
- 只有测试项目依赖 vcpkg，库项目必须保持零依赖。
- vcpkg 的 `x64-windows` 二进制使用动态 CRT，任何项目都不要改成 `/MT`/`/MTd`。

## 依赖——libpg_query（语法校验）

`PGSQL.Tests/libpg_query-18.1.0/` 是一份**预编译**的 libpg_query（PostgreSQL 18.1 解析器的独立 C 库），用户手工放入，不是 vcpkg 产物（vcpkg port 只有 18.0.0）。测试用它把每条生成的 SQL 交给真正的 PG 解析器验证文法：`TestSql.h` 的 `TestUtil::Sql()` helper 在返回字符串之前先调用 `pg_query_parse`，解析失败即测试失败。所有测试因此同时覆盖"字符串精确匹配"和"PG 文法合法"两个断言。

接线（`PGSQL.Tests/PGSQL.Tests.props`）：

- `AdditionalIncludeDirectories` 加 `$(MSBuildThisFileDirectory)libpg_query-18.1.0\include`；`AdditionalLibraryDirectories` 加 `…\lib`；`AdditionalDependencies` 加 `pg_query.lib`。
- **该 lib 是 `/MT`（静态 CRT）编译的**，与其余全部 `/MD` 二进制冲突。props 里用 `IgnoreSpecificDefaultLibraries=LIBCMT` 解决：pg_query 的 CRT 符号改为解析到共享的动态 CRT，链接器不再有 LNK4098，也不会链接进第二份 CRT。（注意元素名是 `IgnoreSpecificDefaultLibraries`，`IgnoreDefaultLibraryNames` 不生效。）

API 要点（`pg_query.h`，有 `extern "C"` 保护）：`PgQueryParseResult pg_query_parse(const char*)`，`result.error == NULL` 即解析成功，用完调 `pg_query_free_parse_result(result)`。error 里有 `message` / `cursorpos` 等字段。它只做解析，不查 catalog——不存在的表和函数也能通过。

曾踩到的坑：PG 规定 `FETCH ... WITH TIES` 必须带 `ORDER BY`（解析期就报错），所以测试用例里 `WithTies()` 要配 `OrderBy(...)`。builder 本身不做这种语义校验——生成非法但可组合的 SQL 是允许的，测试负责按 PG 的规则写合法用例。

## 编译与链接设置

统一在 `PGSQL.Library.props`（库）和 `PGSQL.Tests.props`（测试）里设置，不要在 `.vcxproj` 里重复。

- `/std:c++17`、`/permissive-`（`ConformanceMode`）、`/sdl`（`SDLCheck`）、`/W3` 且 `/WX-`（警告**不是**错误）、`/EHsc`、不使用预编译头（`NotUsing`）、Unicode 字符集。
- Debug：`/Od`、edit-and-continue（`/ZI`）、`/JMC`、`/RTC1`、增量链接。
- Release：`/O2`、`/GL`（全程序优化 -> 链接时代码生成）、`/Gy`、`/Oi`、链接时 `/OPT:REF /OPT:ICF`。
- 新项目文件继续保持动态 CRT 以及 `/sdl`、`/permissive-`。
- **格式约定**：include、link、预处理宏等以 `;` 分隔的值（`AdditionalIncludeDirectories`、`AdditionalLibraryDirectories`、`AdditionalDependencies`、`PreprocessorDefinitions` 等）每个值独占一行，`;` 放在行尾，最后一行是 `%(同名)` 继承项。

## 代码组织与约定

从现有文件观察到的，照着做：

- **头/源文件命名**：公开头文件 `PGSQL/include/PGSQL/<Name>.h`，实现 `PGSQL/source/<Name>.cpp`。使用者 `#include <PGSQL/<Name>.h>`；库内部也用同样的全限定形式（`#include <PGSQL/Version.h>`），不用相对 `..` 路径。
- 所有公开内容放在 `namespace PGSQL`。内部辅助放在 `.cpp` 或匿名命名空间里，不导出。
- 格式：4 空格缩进，Allman 大括号（命名空间、函数、控制流的左大括号单独一行），每个头文件 `#pragma once`，不会抛异常的函数加 `noexcept`。注释和标识符用英文。
- 保持公开接口对 ABI 友好：唯一导出函数 `Render` 只传入 `const Query&`、按值返回 `SqlText`（一个轻量句柄，其 `Data()`/`Size()` 给出 `const char*` 视图）。builder 类型全部 header-only 且 inline，不产生需要跨 DLL 边界的符号；不要让 STL 类型出现在导出函数的签名里，除非将来改为仅静态库分发。

### 新增库文件——检查清单

构建文件清单在**三处**手工维护。新增 `source\X.cpp` 或 `include\PGSQL\X.h` 时：

1. `PGSQL/PGSQL.Library.props`——加 `<ClCompile Include="$(MSBuildThisFileDirectory)source\X.cpp" />` 或 `<ClInclude Include="$(MSBuildThisFileDirectory)include\PGSQL\X.h" />`。**真正参与编译的是这一条。** 两个库 `.vcxproj` 里都不列源文件。
2. `PGSQL/PGSQL.DLL.vcxproj.filters` **和** `PGSQL/PGSQL.LIB.vcxproj.filters`——在 `Source Files` / `Header Files` 下加对应的 `<Filter>` 条目。这是手工维护的重复项，只影响 IDE 显示；两份都要改以保持一致。
3. 新的公开符号加 `PGSQL_API`。

### 新增测试

- 新测试文件：在 `PGSQL.Tests/IntegrationTest/IntegrationTest.vcxproj` 加 `<ClCompile>`，并在对应 `.filters` 加条目（该项目自己列源文件；props 只带设置）。
- 新测试项目：复制 `IntegrationTest.vcxproj`，导入 `$(SolutionDir)PGSQL.Tests\PGSQL.Tests.props`，在 `PGSQL.slnx` 的 `<Folder Name="/PGSQL.Tests/">` 下添加项目。所有测试项目共用同一个 `Tests\` 输出目录。**修改 `PGSQL.slnx` 前先重新读取，不要改动已有的解决方案文件夹结构。**
- 测试风格：`TEST(SuiteName, TestName)`，PascalCase 命名（`SmokeTest.GtestIsLinked`），用 `EXPECT_*`/`ASSERT_*`。
- 改动 `Export.h` 或任何公开头文件后，在**两种**链接模式下（默认 `Shared` 和 `PGSQLLink=Static`）都构建并运行测试——静态 vs DLL 是本项目主要的配置轴。

## 部署 / 消费模型

没有安装或打包步骤。消费者拿 `PGSQL/include/` 加上以下之一：

- **DLL**：`DLL\PGSQL.dll` + `DLL\PGSQL.lib`，不定义任何宏（头文件默认 `dllimport`）；`PGSQL.dll` 必须放在消费者可执行文件旁边。
- **静态库**：`LIB\PGSQL.lib`，对所有包含 PGSQL 头文件的翻译单元定义 `PGSQL_STATIC`。

Debug 和 Release 二进制不可互换（Debug/Release CRT 不同），消费者必须匹配配置。

