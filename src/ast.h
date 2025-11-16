#ifndef CSVSQL_AST_H
#define CSVSQL_AST_H

#include <stdbool.h>
#include <stddef.h>

typedef struct AggregateExpr AggregateExpr;

typedef enum {
    VALUE_EXPR_COLUMN,
    VALUE_EXPR_NUMBER,
    VALUE_EXPR_STRING,
    VALUE_EXPR_AGGREGATE
} ValueExprType;

typedef struct ValueExpr {
    ValueExprType type;
    union {
        char *text;
        double number;
        AggregateExpr *aggregate;
    } data;
} ValueExpr;

typedef enum {
    COMPARATOR_EQ,
    COMPARATOR_NEQ,
    COMPARATOR_LT,
    COMPARATOR_LTE,
    COMPARATOR_GT,
    COMPARATOR_GTE
} Comparator;

typedef enum {
    BOOL_PREDICATE,
    BOOL_AND,
    BOOL_OR,
    BOOL_NOT
} BooleanExprType;

typedef struct BooleanExpr BooleanExpr;

typedef struct PredicateExpr {
    ValueExpr *left;
    Comparator comparator;
    ValueExpr *right;
} PredicateExpr;

struct BooleanExpr {
    BooleanExprType type;
    union {
        struct {
            BooleanExpr *left;
            BooleanExpr *right;
        } binary;
        BooleanExpr *unary;
        PredicateExpr predicate;
    } data;
};

typedef struct ColumnList {
    size_t count;
    char **items;
} ColumnList;

typedef struct StrcatPart {
    bool is_literal;
    char *text;
} StrcatPart;

typedef struct StrcatList {
    size_t count;
    StrcatPart *items;
} StrcatList;

typedef enum {
    AGG_SUM,
    AGG_STRCAT,
    AGG_COUNT
} AggregateType;

struct AggregateExpr {
    AggregateType type;
    ColumnList *columns; /* SUM uses the first element */
    bool count_all;
    StrcatList *strcat_parts;
};

typedef enum {
    SELECT_ITEM_COLUMN,
    SELECT_ITEM_AGGREGATE,
    SELECT_ITEM_STAR
} SelectItemType;

typedef struct SelectItem {
    SelectItemType type;
    char *column_name;
    AggregateExpr *aggregate;
    char *alias;
} SelectItem;

typedef struct SelectList {
    bool select_all;
    size_t count;
    SelectItem **items;
} SelectList;

typedef struct OrderItem {
    char *name;
    bool ascending;
} OrderItem;

typedef struct Query {
    SelectList *select_list;
    char *csv_path;
    BooleanExpr *where_clause;
    ColumnList *group_by;
    BooleanExpr *having_clause;
    AggregateExpr **having_aggregates;
    size_t having_aggregate_count;
    OrderItem **order_by;
    size_t order_by_count;
    bool distinct;
    bool has_limit;
    size_t limit;
} Query;

ValueExpr *value_expr_column(char *name);
ValueExpr *value_expr_number(double number);
ValueExpr *value_expr_string(char *text);
ValueExpr *value_expr_aggregate(AggregateExpr *aggregate);
BooleanExpr *boolean_expr_predicate(ValueExpr *left, Comparator comparator, ValueExpr *right);
BooleanExpr *boolean_expr_binary(BooleanExprType type, BooleanExpr *left, BooleanExpr *right);
BooleanExpr *boolean_expr_not(BooleanExpr *expr);
ColumnList *column_list_create(char *name);
ColumnList *column_list_append(ColumnList *list, char *name);
AggregateExpr *aggregate_sum(char *column);
AggregateExpr *aggregate_strcat(StrcatList *parts);
AggregateExpr *aggregate_count(ColumnList *columns, bool count_all);
StrcatPart strcat_part_column(char *name);
StrcatPart strcat_part_literal(char *text);
StrcatList *strcat_list_create(StrcatPart part);
StrcatList *strcat_list_append(StrcatList *list, StrcatPart part);
SelectItem *select_item_column(char *name, char *alias);
SelectItem *select_item_aggregate(AggregateExpr *aggregate, char *alias);
SelectItem *select_item_star(void);
SelectList *select_list_from_items(SelectItem *item);
SelectList *select_list_append(SelectList *list, SelectItem *item);
SelectList *select_list_star(void);
OrderItem *order_item_create(char *name, bool ascending);
Query *query_create(SelectList *select_list, char *csv_path, BooleanExpr *where_clause, ColumnList *group_by, BooleanExpr *having_clause, OrderItem **order_items, size_t order_count, bool distinct, bool has_limit, size_t limit);
void free_query(Query *query);

#endif
