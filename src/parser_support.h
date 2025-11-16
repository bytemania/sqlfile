#ifndef CSVSQL_PARSER_SUPPORT_H
#define CSVSQL_PARSER_SUPPORT_H

#include "ast.h"

typedef struct GroupClauseHolder {
    ColumnList *columns;
    BooleanExpr *having;
} GroupClauseHolder;

typedef struct LimitClause {
    bool has_limit;
    size_t value;
} LimitClause;

typedef struct OrderClauseHolder {
    OrderItem **items;
    size_t count;
} OrderClauseHolder;

#endif
