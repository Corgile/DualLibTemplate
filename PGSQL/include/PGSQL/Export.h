#pragma once

// PGSQL_STATIC  : consuming (or building) the static library
// PGSQL_EXPORTS : building the DLL
// default      : consuming the DLL
#if defined(PGSQL_STATIC)
#define PGSQL_API
#elif defined(PGSQL_EXPORTS)
#define PGSQL_API __declspec(dllexport)
#else
#define PGSQL_API __declspec(dllimport)
#endif
