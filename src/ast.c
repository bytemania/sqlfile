#include "ast.h"

#include <stdlib.h>
#include <string.h>

static void *xcalloc(size_t count, size_t size) {
    void *ptr = calloc(count, size);
    if (!ptr) {
        abort();
    }
    return ptr;
}

static void free_aggregate(AggregateExpr *agg);

ValueExpr *value_expr_column(char *name) {
    ValueExpr *expr = xcalloc(1, sizeof(ValueExpr));
    expr->type = VALUE_EXPR_COLUMN;
    expr->data.text = name;
    return expr;
}

ValueExpr *value_expr_number(double number) {
    ValueExpr *expr = xcalloc(1, sizeof(ValueExpr));
    expr->type = VALUE_EXPR_NUMBER;
    expr->data.number = number;
    return expr;
}

ValueExpr *value_expr_string(char *text) {
    ValueExpr *expr = xcalloc(1, sizeof(ValueExpr));
    expr->type = VALUE_EXPR_STRING;
    expr->data.text = text;
    return expr;
}

ValueExpr *value_expr_aggregate(AggregateExpr *aggregate) {
    ValueExpr *expr = xcalloc(1, sizeof(ValueExpr));
    expr->type = VALUE_EXPR_AGGREGATE;
    expr->data.aggregate = aggregate;
    return expr;
}

BooleanExpr *boolean_expr_predicate(ValueExpr *left, Comparator comparator, ValueExpr *right) {
    BooleanExpr *expr = xcalloc(1, sizeof(BooleanExpr));
    expr->type = BOOL_PREDICATE;
    expr->data.predicate.left = left;
    expr->data.predicate.comparator = comparator;
    expr->data.predicate.right = right;
    return expr;
}

BooleanExpr *boolean_expr_binary(BooleanExprType type, BooleanExpr *left, BooleanExpr *right) {
    BooleanExpr *expr = xcalloc(1, sizeof(BooleanExpr));
    expr->type = type;
    expr->data.binary.left = left;
    expr->data.binary.right = right;
    return expr;
}

BooleanExpr *boolean_expr_not(BooleanExpr *expr) {
    BooleanExpr *node = xcalloc(1, sizeof(BooleanExpr));
    node->type = BOOL_NOT;
    node->data.unary = expr;
    return node;
}

ColumnList *column_list_create(char *name) {
    ColumnList *list = xcalloc(1, sizeof(ColumnList));
    list->count = 1;
    list->items = xcalloc(1, sizeof(char *));
    list->items[0] = name;
    return list;
}

ColumnList *column_list_append(ColumnList *list, char *name) {
    if (!list) {
        return column_list_create(name);
    }
    char **items = realloc(list->items, sizeof(char *) * (list->count + 1));
    if (!items) {
        abort();
    }
    list->items = items;
    list->items[list->count++] = name;
    return list;
}

AggregateExpr *aggregate_sum(char *column) {
    AggregateExpr *expr = xcalloc(1, sizeof(AggregateExpr));
    expr->type = AGG_SUM;
    expr->columns = column_list_create(column);
    return expr;
}

AggregateExpr *aggregate_strcat(StrcatList *parts) {
    AggregateExpr *expr = xcalloc(1, sizeof(AggregateExpr));
    expr->type = AGG_STRCAT;
    expr->strcat_parts = parts;
    return expr;
}

AggregateExpr *aggregate_count(ColumnList *columns, bool count_all) {
    AggregateExpr *expr = xcalloc(1, sizeof(AggregateExpr));
    expr->type = AGG_COUNT;
    expr->columns = columns;
    expr->count_all = count_all;
    return expr;
}

SelectItem *select_item_column(char *name, char *alias) {
    SelectItem *item = xcalloc(1, sizeof(SelectItem));
    item->type = SELECT_ITEM_COLUMN;
    item->column_name = name;
    item->alias = alias;
    return item;
}

SelectItem *select_item_aggregate(AggregateExpr *aggregate, char *alias) {
    SelectItem *item = xcalloc(1, sizeof(SelectItem));
    item->type = SELECT_ITEM_AGGREGATE;
    item->aggregate = aggregate;
    item->alias = alias;
    return item;
}

SelectItem *select_item_star(void) {
    SelectItem *item = xcalloc(1, sizeof(SelectItem));
    item->type = SELECT_ITEM_STAR;
    return item;
}

SelectList *select_list_from_items(SelectItem *item) {
    SelectList *list = xcalloc(1, sizeof(SelectList));
    list->count = 1;
    list->items = xcalloc(1, sizeof(SelectItem *));
    list->items[0] = item;
    return list;
}

SelectList *select_list_append(SelectList *list, SelectItem *item) {
    if (!list) {
        return select_list_from_items(item);
    }
    SelectItem **items = realloc(list->items, sizeof(SelectItem *) * (list->count + 1));
    if (!items) {
        abort();
    }
    list->items = items;
    list->items[list->count++] = item;
    return list;
}

SelectList *select_list_star(void) {
    SelectList *list = xcalloc(1, sizeof(SelectList));
    list->select_all = true;
    return list;
}

OrderItem *order_item_create(char *name, bool ascending) {
    OrderItem *item = xcalloc(1, sizeof(OrderItem));
    item->name = name;
    item->ascending = ascending;
    return item;
}

StrcatPart strcat_part_column(char *name) {
    StrcatPart part = {0};
    part.is_literal = false;
    part.text = name;
    return part;
}

StrcatPart strcat_part_literal(char *text) {
    StrcatPart part = {0};
    part.is_literal = true;
    part.text = text;
    return part;
}

StrcatList *strcat_list_create(StrcatPart part) {
    StrcatList *list = xcalloc(1, sizeof(StrcatList));
    list->count = 1;
    list->items = xcalloc(1, sizeof(StrcatPart));
    list->items[0] = part;
    return list;
}

StrcatList *strcat_list_append(StrcatList *list, StrcatPart part) {
    if (!list) {
        return strcat_list_create(part);
    }
    StrcatPart *items = realloc(list->items, sizeof(StrcatPart) * (list->count + 1));
    if (!items) {
        abort();
    }
    list->items = items;
    list->items[list->count++] = part;
    return list;
}

static bool aggregate_list_contains(AggregateExpr **items, size_t count, AggregateExpr *expr) {
    if (!expr) {
        return true;
    }
    for (size_t i = 0; i < count; ++i) {
        if (items[i] == expr) {
            return true;
        }
    }
    return false;
}

static void collect_value_aggregates(ValueExpr *value, AggregateExpr ***items, size_t *count) {
    if (!value || !items || !count) {
        return;
    }
    if (value->type == VALUE_EXPR_AGGREGATE && value->data.aggregate) {
        if (aggregate_list_contains(*items, *count, value->data.aggregate)) {
            return;
        }
        AggregateExpr **list = realloc(*items, sizeof(AggregateExpr *) * (*count + 1));
        if (!list) {
            abort();
        }
        list[*count] = value->data.aggregate;
        *items = list;
        ++(*count);
    }
}

static void collect_boolean_aggregates(BooleanExpr *expr, AggregateExpr ***items, size_t *count) {
    if (!expr || !items || !count) {
        return;
    }
    switch (expr->type) {
        case BOOL_PREDICATE:
            collect_value_aggregates(expr->data.predicate.left, items, count);
            collect_value_aggregates(expr->data.predicate.right, items, count);
            break;
        case BOOL_AND:
        case BOOL_OR:
            collect_boolean_aggregates(expr->data.binary.left, items, count);
            collect_boolean_aggregates(expr->data.binary.right, items, count);
            break;
        case BOOL_NOT:
            collect_boolean_aggregates(expr->data.unary, items, count);
            break;
    }
}

Query *query_create(SelectList *select_list, char *csv_path, BooleanExpr *where_clause, ColumnList *group_by, BooleanExpr *having_clause, OrderItem **order_items, size_t order_count, bool distinct, bool has_limit, size_t limit) {
    Query *query = xcalloc(1, sizeof(Query));
    query->select_list = select_list;
    query->csv_path = csv_path;
    query->where_clause = where_clause;
    query->group_by = group_by;
    query->having_clause = having_clause;
    collect_boolean_aggregates(query->having_clause, &query->having_aggregates, &query->having_aggregate_count);
    query->order_by = order_items;
    query->order_by_count = order_count;
    query->distinct = distinct;
    query->has_limit = has_limit;
    query->limit = limit;
    return query;
}

static void free_value_expr(ValueExpr *expr) {
    if (!expr) {
        return;
    }
    switch (expr->type) {
        case VALUE_EXPR_COLUMN:
        case VALUE_EXPR_STRING:
            free(expr->data.text);
            break;
        case VALUE_EXPR_NUMBER:
            break;
        case VALUE_EXPR_AGGREGATE:
            free_aggregate(expr->data.aggregate);
            break;
    }
    free(expr);
}

static void free_boolean_expr(BooleanExpr *expr) {
    if (!expr) {
        return;
    }
    switch (expr->type) {
        case BOOL_PREDICATE:
            free_value_expr(expr->data.predicate.left);
            free_value_expr(expr->data.predicate.right);
            break;
        case BOOL_AND:
        case BOOL_OR:
            free_boolean_expr(expr->data.binary.left);
            free_boolean_expr(expr->data.binary.right);
            break;
        case BOOL_NOT:
            free_boolean_expr(expr->data.unary);
            break;
    }
    free(expr);
}

static void free_column_list(ColumnList *list) {
    if (!list) {
        return;
    }
    for (size_t i = 0; i < list->count; ++i) {
        free(list->items[i]);
    }
    free(list->items);
    free(list);
}

static void free_aggregate(AggregateExpr *agg) {
    if (!agg) {
        return;
    }
    free_column_list(agg->columns);
    if (agg->strcat_parts) {
        for (size_t i = 0; i < agg->strcat_parts->count; ++i) {
            free(agg->strcat_parts->items[i].text);
        }
        free(agg->strcat_parts->items);
        free(agg->strcat_parts);
    }
    free(agg);
}

static void free_select_item(SelectItem *item) {
    if (!item) {
        return;
    }
    free(item->alias);
    switch (item->type) {
        case SELECT_ITEM_COLUMN:
            free(item->column_name);
            break;
        case SELECT_ITEM_AGGREGATE:
            free_aggregate(item->aggregate);
            break;
        case SELECT_ITEM_STAR:
            break;
    }
    free(item);
}

static void free_select_list(SelectList *list) {
    if (!list) {
        return;
    }
    for (size_t i = 0; i < list->count; ++i) {
        free_select_item(list->items[i]);
    }
    free(list->items);
    free(list);
}

static void free_order_items(OrderItem **items, size_t count) {
    if (!items) {
        return;
    }
    for (size_t i = 0; i < count; ++i) {
        if (items[i]) {
            free(items[i]->name);
            free(items[i]);
        }
    }
    free(items);
}

void free_query(Query *query) {
    if (!query) {
        return;
    }
    free_select_list(query->select_list);
    free(query->csv_path);
    free_boolean_expr(query->where_clause);
    free_column_list(query->group_by);
    free_boolean_expr(query->having_clause);
    free_order_items(query->order_by, query->order_by_count);
    free(query->having_aggregates);
    free(query);
}
