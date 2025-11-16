#define _GNU_SOURCE
#include "executor.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define GROUP_KEY_DELIM '\x1F'

typedef struct {
    size_t count;
    char **names;
} CsvSchema;

typedef struct {
    CsvSchema *schema;
    char **values;
} RowContext;

typedef struct {
    bool has_number;
    double number;
    bool has_string;
    const char *string;
    char *owned_string;
} ValueEval;

typedef struct {
    AggregateType type;
    double sum;
    char *buffer;
    size_t length;
    size_t capacity;
} AggregateState;

typedef struct {
    char *key;
    char **group_values;
    AggregateState **aggregate_states;
    AggregateState **having_states;
} GroupEntry;

typedef struct {
    GroupEntry *entries;
    size_t count;
    size_t capacity;
} GroupCollection;

typedef struct {
    char ***rows;
    size_t count;
    size_t capacity;
} OutputRows;

static char *dup_string(const char *text) {
    if (!text) {
        return NULL;
    }
    size_t len = strlen(text);
    char *copy = malloc(len + 1);
    if (!copy) {
        perror("malloc");
        exit(EXIT_FAILURE);
    }
    memcpy(copy, text, len + 1);
    return copy;
}

static void free_string_array(char **items, size_t count) {
    if (!items) {
        return;
    }
    for (size_t i = 0; i < count; ++i) {
        free(items[i]);
    }
    free(items);
}

static void value_eval_cleanup(ValueEval *value) {
    free(value->owned_string);
    value->owned_string = NULL;
}

static const char *value_eval_as_string(ValueEval *value) {
    if (value->has_string) {
        return value->string ? value->string : "";
    }
    if (!value->has_number) {
        return "";
    }
    char buffer[64];
    int written = snprintf(buffer, sizeof(buffer), "%g", value->number);
    if (written < 0) {
        return "";
    }
    value->owned_string = dup_string(buffer);
    value->has_string = true;
    value->string = value->owned_string;
    return value->string;
}

static bool parse_numeric(const char *text, double *out_value) {
    if (!text) {
        return false;
    }
    char *end = NULL;
    double value = strtod(text, &end);
    if (end == text) {
        return false;
    }
    while (*end) {
        if (!isspace((unsigned char)*end)) {
            return false;
        }
        ++end;
    }
    *out_value = value;
    return true;
}

static bool value_eval_as_number(ValueEval *value, double *out_value) {
    if (value->has_number) {
        *out_value = value->number;
        return true;
    }
    if (!value->has_string) {
        return false;
    }
    return parse_numeric(value->string, out_value);
}

static int schema_column_index(const CsvSchema *schema, const char *name) {
    if (!schema || !name) {
        return -1;
    }
    for (size_t i = 0; i < schema->count; ++i) {
        if (strcasecmp(schema->names[i], name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static const char *row_get_value(RowContext *ctx, const char *column) {
    int idx = schema_column_index(ctx->schema, column);
    if (idx < 0) {
        return "";
    }
    return ctx->values[idx] ? ctx->values[idx] : "";
}

static AggregateState *find_having_state(const Query *query, GroupEntry *entry, AggregateExpr *expr) {
    if (!query || !entry || !expr || query->having_aggregate_count == 0 || !entry->having_states) {
        return NULL;
    }
    for (size_t i = 0; i < query->having_aggregate_count; ++i) {
        if (query->having_aggregates[i] == expr) {
            return entry->having_states[i];
        }
    }
    return NULL;
}

static ValueEval evaluate_value_expr(ValueExpr *expr, RowContext *ctx, Query *query, GroupEntry *entry) {
    ValueEval result = {0};
    if (!expr) {
        return result;
    }
    switch (expr->type) {
        case VALUE_EXPR_COLUMN:
            result.has_string = true;
            result.string = row_get_value(ctx, expr->data.text);
            break;
        case VALUE_EXPR_NUMBER:
            result.has_number = true;
            result.number = expr->data.number;
            break;
        case VALUE_EXPR_STRING:
            result.has_string = true;
            result.string = expr->data.text;
            break;
        case VALUE_EXPR_AGGREGATE: {
            AggregateState *state = find_having_state(query, entry, expr->data.aggregate);
            if (!state) {
                break;
            }
            if (expr->data.aggregate->type == AGG_STRCAT) {
                result.has_string = true;
                result.string = state->buffer ? state->buffer : "";
            } else {
                result.has_number = true;
                result.number = state->sum;
            }
            break;
        }
    }
    return result;
}

static bool evaluate_predicate(PredicateExpr *expr, RowContext *ctx, Query *query, GroupEntry *entry) {
    ValueEval left = evaluate_value_expr(expr->left, ctx, query, entry);
    ValueEval right = evaluate_value_expr(expr->right, ctx, query, entry);
    double left_num, right_num;
    bool left_is_num = value_eval_as_number(&left, &left_num);
    bool right_is_num = value_eval_as_number(&right, &right_num);
    bool result = false;
    if (left_is_num && right_is_num) {
        switch (expr->comparator) {
            case COMPARATOR_EQ: result = (left_num == right_num); break;
            case COMPARATOR_NEQ: result = (left_num != right_num); break;
            case COMPARATOR_LT: result = (left_num < right_num); break;
            case COMPARATOR_LTE: result = (left_num <= right_num); break;
            case COMPARATOR_GT: result = (left_num > right_num); break;
            case COMPARATOR_GTE: result = (left_num >= right_num); break;
        }
    } else {
        const char *left_str = value_eval_as_string(&left);
        const char *right_str = value_eval_as_string(&right);
        int cmp = strcmp(left_str, right_str);
        switch (expr->comparator) {
            case COMPARATOR_EQ: result = (cmp == 0); break;
            case COMPARATOR_NEQ: result = (cmp != 0); break;
            case COMPARATOR_LT: result = (cmp < 0); break;
            case COMPARATOR_LTE: result = (cmp <= 0); break;
            case COMPARATOR_GT: result = (cmp > 0); break;
            case COMPARATOR_GTE: result = (cmp >= 0); break;
        }
    }
    value_eval_cleanup(&left);
    value_eval_cleanup(&right);
    return result;
}

static bool evaluate_boolean(BooleanExpr *expr, RowContext *ctx, Query *query, GroupEntry *entry) {
    if (!expr) {
        return true;
    }
    switch (expr->type) {
        case BOOL_PREDICATE:
            return evaluate_predicate(&expr->data.predicate, ctx, query, entry);
        case BOOL_AND:
            return evaluate_boolean(expr->data.binary.left, ctx, query, entry) &&
                   evaluate_boolean(expr->data.binary.right, ctx, query, entry);
        case BOOL_OR:
            return evaluate_boolean(expr->data.binary.left, ctx, query, entry) ||
                   evaluate_boolean(expr->data.binary.right, ctx, query, entry);
        case BOOL_NOT:
            return !evaluate_boolean(expr->data.unary, ctx, query, entry);
    }
    return false;
}

static int parse_csv_line(const char *line, char ***values_out, size_t *count_out) {
    size_t len = strlen(line);
    char *field = malloc(len + 1);
    if (!field) {
        return -1;
    }
    size_t field_len = 0;
    bool in_quotes = false;
    size_t capacity = 8;
    size_t count = 0;
    char **values = malloc(capacity * sizeof(char *));
    if (!values) {
        free(field);
        return -1;
    }
    for (size_t i = 0; i < len; ++i) {
        char c = line[i];
        bool at_end = (i == len - 1);
        if (c == '\r' || c == '\n') {
            if (in_quotes) {
                field[field_len++] = c;
            } else if (at_end) {
                continue;
            } else {
                continue;
            }
        } else if (c == '"') {
            if (in_quotes && i + 1 < len && line[i + 1] == '"') {
                field[field_len++] = '"';
                ++i;
            } else {
                in_quotes = !in_quotes;
            }
        } else if (c == ',' && !in_quotes) {
            field[field_len] = '\0';
            if (count == capacity) {
                capacity *= 2;
                char **tmp = realloc(values, capacity * sizeof(char *));
                if (!tmp) {
                    free(field);
                    free_string_array(values, count);
                    return -1;
                }
                values = tmp;
            }
            values[count++] = dup_string(field);
            field_len = 0;
        } else {
            field[field_len++] = c;
        }
    }
    field[field_len] = '\0';
    if (count == capacity) {
        capacity += 1;
        char **tmp = realloc(values, capacity * sizeof(char *));
        if (!tmp) {
            free(field);
            free_string_array(values, count);
            return -1;
        }
    }
    values[count++] = dup_string(field);
    free(field);
    *values_out = values;
    *count_out = count;
    return 0;
}

static int ensure_row_width(char ***values_ptr, size_t *count_ptr, size_t target) {
    if (!values_ptr || !*values_ptr) {
        return -1;
    }
    if (*count_ptr >= target) {
        return 0;
    }
    char **resized = realloc(*values_ptr, target * sizeof(char *));
    if (!resized) {
        return -1;
    }
    for (size_t i = *count_ptr; i < target; ++i) {
        resized[i] = dup_string("");
    }
    *values_ptr = resized;
    *count_ptr = target;
    return 0;
}

static void print_csv_value(const char *value) {
    if (!value) {
        value = "";
    }
    bool needs_quotes = false;
    for (const char *p = value; *p; ++p) {
        if (*p == ',' || *p == '"' || *p == '\n' || *p == '\r') {
            needs_quotes = true;
            break;
        }
    }
    if (!needs_quotes) {
        fputs(value, stdout);
        return;
    }
    fputc('"', stdout);
    for (const char *p = value; *p; ++p) {
        if (*p == '"') {
            fputc('"', stdout);
        }
        fputc(*p, stdout);
    }
    fputc('"', stdout);
}

static void print_csv_row(char **values, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        if (i > 0) {
            fputc(',', stdout);
        }
        print_csv_value(values[i]);
    }
    fputc('\n', stdout);
}

static AggregateState *aggregate_state_create(AggregateExpr *expr) {
    AggregateState *state = calloc(1, sizeof(AggregateState));
    if (!state) {
        return NULL;
    }
    state->type = expr->type;
    return state;
}

static void aggregate_state_append_text(AggregateState *state, const char *text) {
    if (!text) {
        text = "";
    }
    size_t addition = strlen(text);
    size_t required = state->length + addition + 1;
    if (required > state->capacity) {
        size_t new_capacity = state->capacity ? state->capacity * 2 : 64;
        while (new_capacity < required) {
            new_capacity *= 2;
        }
        char *buffer = realloc(state->buffer, new_capacity);
        if (!buffer) {
            return;
        }
        state->buffer = buffer;
        state->capacity = new_capacity;
    }
    memcpy(state->buffer + state->length, text, addition);
    state->length += addition;
    state->buffer[state->length] = '\0';
}

static void aggregate_state_add_row(AggregateState *state, AggregateExpr *expr, RowContext *ctx) {
    if (!state || !expr) {
        return;
    }
    if (expr->type == AGG_SUM) {
        const char *value = row_get_value(ctx, expr->columns->items[0]);
        double number = 0.0;
        if (parse_numeric(value, &number)) {
            state->sum += number;
        }
    } else if (expr->type == AGG_STRCAT) {
        if (!expr->strcat_parts) {
            return;
        }
        for (size_t i = 0; i < expr->strcat_parts->count; ++i) {
            StrcatPart *part = &expr->strcat_parts->items[i];
            const char *text = part->is_literal ? part->text : row_get_value(ctx, part->text);
            aggregate_state_append_text(state, text);
        }
    } else if (expr->type == AGG_COUNT) {
        if (expr->count_all || !expr->columns || expr->columns->count == 0) {
            state->sum += 1.0;
        } else {
            const char *value = row_get_value(ctx, expr->columns->items[0]);
            if (value && value[0] != '\0') {
                state->sum += 1.0;
            }
        }
    }
}

static char *aggregate_state_result(AggregateState *state) {
    if (!state) {
        return dup_string("");
    }
    if (state->type == AGG_SUM || state->type == AGG_COUNT) {
        char buffer[64];
        if (state->type == AGG_COUNT) {
            snprintf(buffer, sizeof(buffer), "%.0f", state->sum);
        } else {
            snprintf(buffer, sizeof(buffer), "%g", state->sum);
        }
        return dup_string(buffer);
    }
    if (!state->buffer) {
        return dup_string("");
    }
    return dup_string(state->buffer);
}

static void aggregate_state_free(AggregateState *state) {
    if (!state) {
        return;
    }
    free(state->buffer);
    free(state);
}

static bool select_list_has_aggregate(SelectList *list) {
    if (!list) {
        return false;
    }
    for (size_t i = 0; i < list->count; ++i) {
        if (list->items[i]->type == SELECT_ITEM_AGGREGATE) {
            return true;
        }
    }
    return false;
}

static char *build_group_key(const char **values, size_t count) {
    if (count == 0) {
        return dup_string("");
    }
    size_t total = 0;
    for (size_t i = 0; i < count; ++i) {
        total += strlen(values[i] ? values[i] : "");
    }
    total += count;
    char *key = malloc(total + 1);
    if (!key) {
        return NULL;
    }
    size_t offset = 0;
    for (size_t i = 0; i < count; ++i) {
        const char *value = values[i] ? values[i] : "";
        size_t len = strlen(value);
        memcpy(key + offset, value, len);
        offset += len;
        key[offset++] = GROUP_KEY_DELIM;
    }
    key[offset] = '\0';
    return key;
}

static char **copy_group_values(const char **values, size_t count) {
    if (count == 0) {
        return NULL;
    }
    char **copies = calloc(count, sizeof(char *));
    if (!copies) {
        return NULL;
    }
    for (size_t i = 0; i < count; ++i) {
        copies[i] = dup_string(values[i]);
    }
    return copies;
}

typedef struct {
    char **keys;
    size_t count;
    size_t capacity;
} DistinctTracker;

static void distinct_tracker_free(DistinctTracker *tracker) {
    if (!tracker || !tracker->keys) {
        return;
    }
    for (size_t i = 0; i < tracker->count; ++i) {
        free(tracker->keys[i]);
    }
    free(tracker->keys);
    tracker->keys = NULL;
    tracker->count = 0;
    tracker->capacity = 0;
}

static bool distinct_tracker_check_and_add(DistinctTracker *tracker, const char **values, size_t count) {
    if (!tracker) {
        return false;
    }
    char *key = build_group_key(values, count);
    if (!key) {
        return false;
    }
    for (size_t i = 0; i < tracker->count; ++i) {
        if (strcmp(tracker->keys[i], key) == 0) {
            free(key);
            return true;
        }
    }
    if (tracker->count == tracker->capacity) {
        size_t new_capacity = tracker->capacity ? tracker->capacity * 2 : 8;
        char **new_keys = realloc(tracker->keys, new_capacity * sizeof(char *));
        if (!new_keys) {
            free(key);
            return false;
        }
        tracker->keys = new_keys;
        tracker->capacity = new_capacity;
    }
    tracker->keys[tracker->count++] = key;
    return false;
}

static char **copy_row_values(char **values, size_t count) {
    char **copy = calloc(count, sizeof(char *));
    if (!copy) {
        return NULL;
    }
    for (size_t i = 0; i < count; ++i) {
        copy[i] = dup_string(values[i]);
        if (!copy[i]) {
            free_string_array(copy, i);
            return NULL;
        }
    }
    return copy;
}

static bool output_rows_append(OutputRows *out, char **values) {
    if (!out) {
        return false;
    }
    if (out->count == out->capacity) {
        size_t new_capacity = out->capacity ? out->capacity * 2 : 8;
        char ***rows = realloc(out->rows, new_capacity * sizeof(char **));
        if (!rows) {
            return false;
        }
        out->rows = rows;
        out->capacity = new_capacity;
    }
    out->rows[out->count++] = values;
    return true;
}

static void output_rows_free(OutputRows *out, size_t width) {
    if (!out || !out->rows) {
        return;
    }
    for (size_t i = 0; i < out->count; ++i) {
        free_string_array(out->rows[i], width);
    }
    free(out->rows);
    out->rows = NULL;
    out->count = 0;
    out->capacity = 0;
}

static bool limit_reached(const Query *query, size_t emitted_rows) {
    return query && query->has_limit && emitted_rows >= query->limit;
}

static char *format_default_alias(const SelectItem *item) {
    if (item->alias) {
        return dup_string(item->alias);
    }
    if (item->type == SELECT_ITEM_COLUMN) {
        return dup_string(item->column_name);
    }
    if (item->type == SELECT_ITEM_AGGREGATE && item->aggregate) {
        const char *column = "*";
        if (item->aggregate->type == AGG_STRCAT) {
            if (item->aggregate->strcat_parts && item->aggregate->strcat_parts->count > 0) {
                column = item->aggregate->strcat_parts->items[0].text;
            }
        } else if (item->aggregate->columns && item->aggregate->columns->count > 0) {
            column = item->aggregate->columns->items[0];
        }
        const char *prefix = "AGG";
        switch (item->aggregate->type) {
            case AGG_SUM:
                prefix = "SUM";
                break;
            case AGG_STRCAT:
                prefix = "STRCAT";
                break;
            case AGG_COUNT:
                prefix = "COUNT";
                break;
        }
        size_t buf_len = strlen(prefix) + strlen(column) + 4;
        char *buffer = malloc(buf_len);
        if (!buffer) {
            return dup_string("");
        }
        snprintf(buffer, buf_len, "%s(%s)", prefix, column);
        return buffer;
    }
    return dup_string("*");
}

static int resolve_select_list_index(const Query *query, const char *name) {
    if (!query || !name || !query->select_list) {
        return -1;
    }
    for (size_t i = 0; i < query->select_list->count; ++i) {
        SelectItem *item = query->select_list->items[i];
        if (item->alias && strcasecmp(item->alias, name) == 0) {
            return (int)i;
        }
        if (item->type == SELECT_ITEM_COLUMN && item->column_name && strcasecmp(item->column_name, name) == 0) {
            return (int)i;
        }
        if (item->type == SELECT_ITEM_AGGREGATE && !item->alias) {
            char *generated = format_default_alias(item);
            if (generated) {
                int match = (strcasecmp(generated, name) == 0);
                free(generated);
                if (match) {
                    return (int)i;
                }
            }
        }
    }
    return -1;
}

static int *compute_order_indexes(const Query *query, const CsvSchema *schema, bool aggregated_mode) {
    if (!query || query->order_by_count == 0) {
        return NULL;
    }
    int *indexes = calloc(query->order_by_count, sizeof(int));
    if (!indexes) {
        return NULL;
    }
    for (size_t i = 0; i < query->order_by_count; ++i) {
        OrderItem *order = query->order_by[i];
        int idx = -1;
        if (query->select_list->select_all && !aggregated_mode) {
            if (!schema) {
                fprintf(stderr, "ORDER BY requires column metadata.\n");
                free(indexes);
                return NULL;
            }
            idx = schema_column_index(schema, order->name);
        } else {
            idx = resolve_select_list_index(query, order->name);
        }
        if (idx < 0) {
            fprintf(stderr, "ORDER BY column %s is not available in the result set.\n", order->name);
            free(indexes);
            return NULL;
        }
        indexes[i] = idx;
    }
    return indexes;
}

static Query *g_sort_query = NULL;
static int *g_sort_indexes = NULL;

static int compare_rows_adapter(const void *lhs, const void *rhs) {
    char **const *left_ptr = lhs;
    char **const *right_ptr = rhs;
    char **left = *left_ptr;
    char **right = *right_ptr;
    for (size_t i = 0; i < g_sort_query->order_by_count; ++i) {
        int idx = g_sort_indexes[i];
        const char *lval = left[idx] ? left[idx] : "";
        const char *rval = right[idx] ? right[idx] : "";
        int cmp = strcmp(lval, rval);
        if (cmp != 0) {
            return g_sort_query->order_by[i]->ascending ? cmp : -cmp;
        }
    }
    return 0;
}

static int emit_sorted_rows(Query *query, OutputRows *rows, size_t row_width, int *order_indexes) {
    if (!rows) {
        return 0;
    }
    if (query->order_by_count > 0 && rows->count > 1) {
        g_sort_query = query;
        g_sort_indexes = order_indexes;
        qsort(rows->rows, rows->count, sizeof(char **), compare_rows_adapter);
        g_sort_query = NULL;
        g_sort_indexes = NULL;
    }
    size_t limit = query->has_limit ? query->limit : rows->count;
    size_t printed = 0;
    for (size_t i = 0; i < rows->count && printed < limit; ++i) {
        print_csv_row(rows->rows[i], row_width);
        ++printed;
    }
    output_rows_free(rows, row_width);
    return 0;
}

static void print_header(Query *query, CsvSchema *schema, bool aggregated) {
    if (query->select_list->select_all && !aggregated) {
        print_csv_row(schema->names, schema->count);
        return;
    }
    size_t count = query->select_list->count;
    char **values = calloc(count, sizeof(char *));
    if (!values) {
        return;
    }
    for (size_t i = 0; i < count; ++i) {
        values[i] = format_default_alias(query->select_list->items[i]);
    }
    print_csv_row(values, count);
    free_string_array(values, count);
}

static bool validate_aggregated_select(Query *query, bool has_group_by, bool has_aggregates) {
    if (!query->select_list) {
        return false;
    }
    if (query->select_list->select_all && (has_group_by || has_aggregates)) {
        fprintf(stderr, "SELECT * is not allowed with GROUP BY or aggregate functions\n");
        return false;
    }
    if (has_group_by) {
        for (size_t i = 0; i < query->select_list->count; ++i) {
            SelectItem *item = query->select_list->items[i];
            if (item->type == SELECT_ITEM_COLUMN) {
                bool found = false;
                for (size_t j = 0; j < query->group_by->count; ++j) {
                    if (strcasecmp(item->column_name, query->group_by->items[j]) == 0) {
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    fprintf(stderr, "Column %s must appear in GROUP BY\n", item->column_name);
                    return false;
                }
            } else if (item->type == SELECT_ITEM_STAR) {
                fprintf(stderr, "'*' is not supported inside GROUP BY queries\n");
                return false;
            }
        }
        return true;
    }
    if (has_aggregates) {
        for (size_t i = 0; i < query->select_list->count; ++i) {
            SelectItem *item = query->select_list->items[i];
            if (item->type != SELECT_ITEM_AGGREGATE) {
                fprintf(stderr, "Only aggregate expressions are allowed without GROUP BY\n");
                return false;
            }
        }
    }
    return true;
}

static int execute_simple(Query *query, CsvSchema *schema, FILE *fp) {
    bool needs_sort = query->order_by_count > 0;
    int *order_indexes = NULL;
    if (needs_sort) {
        order_indexes = compute_order_indexes(query, schema, false);
        if (!order_indexes) {
            return 1;
        }
    }
    print_header(query, schema, false);
    char *line = NULL;
    size_t cap = 0;
    size_t emitted = 0;
    DistinctTracker tracker = {0};
    OutputRows ordered_rows = {0};
    size_t row_width = query->select_list->select_all ? schema->count : query->select_list->count;
    while (getline(&line, &cap, fp) != -1) {
        char **values = NULL;
        size_t count = 0;
        if (parse_csv_line(line, &values, &count) != 0) {
            free(line);
            free(order_indexes);
            output_rows_free(&ordered_rows, row_width);
            distinct_tracker_free(&tracker);
            return 1;
        }
        if (ensure_row_width(&values, &count, schema->count) != 0) {
            free_string_array(values, count);
            free(line);
            free(order_indexes);
            output_rows_free(&ordered_rows, row_width);
            distinct_tracker_free(&tracker);
            return 1;
        }
        RowContext ctx = { .schema = schema, .values = values };
        if (evaluate_boolean(query->where_clause, &ctx, query, NULL)) {
            if (!needs_sort && limit_reached(query, emitted)) {
                free_string_array(values, count);
                break;
            }
            if (query->select_list->select_all) {
                if (query->distinct && distinct_tracker_check_and_add(&tracker, (const char **)values, schema->count)) {
                    free_string_array(values, count);
                    continue;
                }
                if (needs_sort) {
                    char **row_copy = copy_row_values(values, schema->count);
                    if (!row_copy) {
                        free_string_array(values, count);
                        free(line);
                        free(order_indexes);
                        output_rows_free(&ordered_rows, row_width);
                        distinct_tracker_free(&tracker);
                        return 1;
                    }
                    if (!output_rows_append(&ordered_rows, row_copy)) {
                        free_string_array(row_copy, schema->count);
                        free_string_array(values, count);
                        free(line);
                        free(order_indexes);
                        output_rows_free(&ordered_rows, row_width);
                        distinct_tracker_free(&tracker);
                        return 1;
                    }
                } else {
                    print_csv_row(values, schema->count);
                }
            } else {
                size_t select_count = query->select_list->count;
                char **row_values = calloc(select_count, sizeof(char *));
                if (!row_values) {
                    free_string_array(values, count);
                    free(line);
                    free(order_indexes);
                    output_rows_free(&ordered_rows, row_width);
                    distinct_tracker_free(&tracker);
                    return 1;
                }
                for (size_t i = 0; i < select_count; ++i) {
                    SelectItem *item = query->select_list->items[i];
                    if (item->type == SELECT_ITEM_COLUMN) {
                        row_values[i] = dup_string(row_get_value(&ctx, item->column_name));
                    }
                }
                if (query->distinct && distinct_tracker_check_and_add(&tracker, (const char **)row_values, select_count)) {
                    free_string_array(row_values, select_count);
                    free_string_array(values, count);
                    continue;
                }
                if (needs_sort) {
                    if (!output_rows_append(&ordered_rows, row_values)) {
                        free_string_array(row_values, select_count);
                        free_string_array(values, count);
                        free(line);
                        free(order_indexes);
                        output_rows_free(&ordered_rows, row_width);
                        distinct_tracker_free(&tracker);
                        return 1;
                    }
                } else {
                    print_csv_row(row_values, select_count);
                    free_string_array(row_values, select_count);
                }
            }
            if (!needs_sort) {
                emitted++;
            }
        }
        free_string_array(values, count);
    }
    free(line);
    distinct_tracker_free(&tracker);
    if (needs_sort) {
        int rc = emit_sorted_rows(query, &ordered_rows, row_width, order_indexes);
        free(order_indexes);
        return rc;
    }
    free(order_indexes);
    return 0;
}

static GroupEntry *group_collection_find(GroupCollection *collection, const char *key) {
    for (size_t i = 0; i < collection->count; ++i) {
        if (strcmp(collection->entries[i].key, key) == 0) {
            return &collection->entries[i];
        }
    }
    return NULL;
}

static GroupEntry *group_collection_add(GroupCollection *collection, const char *key, char **group_values, size_t group_count, Query *query) {
    if (collection->count == collection->capacity) {
        size_t new_capacity = collection->capacity ? collection->capacity * 2 : 8;
        GroupEntry *entries = realloc(collection->entries, new_capacity * sizeof(GroupEntry));
        if (!entries) {
            return NULL;
        }
        collection->entries = entries;
        collection->capacity = new_capacity;
    }
    GroupEntry *entry = &collection->entries[collection->count++];
    entry->key = dup_string(key);
    entry->group_values = group_count ? group_values : NULL;
    entry->aggregate_states = NULL;
    entry->having_states = NULL;
    if (query->select_list->count > 0) {
        entry->aggregate_states = calloc(query->select_list->count, sizeof(AggregateState *));
        if (!entry->aggregate_states) {
            free(entry->key);
            if (entry->group_values) {
                free_string_array(entry->group_values, group_count);
            }
            --collection->count;
            return NULL;
        }
        for (size_t i = 0; i < query->select_list->count; ++i) {
            SelectItem *item = query->select_list->items[i];
            if (item->type == SELECT_ITEM_AGGREGATE) {
                entry->aggregate_states[i] = aggregate_state_create(item->aggregate);
            }
        }
    }
    if (query->having_aggregate_count > 0) {
        entry->having_states = calloc(query->having_aggregate_count, sizeof(AggregateState *));
        if (!entry->having_states) {
            free(entry->key);
            if (entry->group_values) {
                free_string_array(entry->group_values, group_count);
            }
            if (entry->aggregate_states) {
                for (size_t i = 0; i < query->select_list->count; ++i) {
                    aggregate_state_free(entry->aggregate_states[i]);
                }
                free(entry->aggregate_states);
            }
            --collection->count;
            return NULL;
        }
        for (size_t i = 0; i < query->having_aggregate_count; ++i) {
            entry->having_states[i] = aggregate_state_create(query->having_aggregates[i]);
        }
    }
    return entry;
}

static void free_group_collection(GroupCollection *collection, Query *query, size_t group_value_count) {
    if (!collection || !collection->entries) {
        return;
    }
    for (size_t i = 0; i < collection->count; ++i) {
        GroupEntry *entry = &collection->entries[i];
        free(entry->key);
        if (entry->group_values) {
            free_string_array(entry->group_values, group_value_count);
        }
        if (entry->aggregate_states) {
            for (size_t j = 0; j < query->select_list->count; ++j) {
                aggregate_state_free(entry->aggregate_states[j]);
            }
            free(entry->aggregate_states);
        }
        if (entry->having_states) {
            for (size_t j = 0; j < query->having_aggregate_count; ++j) {
                aggregate_state_free(entry->having_states[j]);
            }
            free(entry->having_states);
        }
    }
    free(collection->entries);
    collection->entries = NULL;
    collection->count = 0;
    collection->capacity = 0;
}

static int execute_grouped(Query *query, CsvSchema *schema, FILE *fp, bool has_group_by) {
    bool needs_sort = query->order_by_count > 0;
    int *order_indexes = NULL;
    if (needs_sort) {
        order_indexes = compute_order_indexes(query, NULL, true);
        if (!order_indexes) {
            return 1;
        }
    }
    GroupCollection groups = {0};
    char *line = NULL;
    size_t cap = 0;
    int rc = 0;
    while (getline(&line, &cap, fp) != -1) {
        char **values = NULL;
        size_t count = 0;
        if (parse_csv_line(line, &values, &count) != 0) {
            rc = 1;
            goto cleanup;
        }
        if (ensure_row_width(&values, &count, schema->count) != 0) {
            free_string_array(values, count);
            rc = 1;
            goto cleanup;
        }
        RowContext ctx = { .schema = schema, .values = values };
        if (!evaluate_boolean(query->where_clause, &ctx, query, NULL)) {
            free_string_array(values, count);
            continue;
        }
        size_t group_count = has_group_by ? query->group_by->count : 0;
        const char **group_refs = NULL;
        if (group_count > 0) {
            group_refs = calloc(group_count, sizeof(char *));
            if (!group_refs) {
                free_string_array(values, count);
                rc = 1;
                goto cleanup;
            }
            for (size_t i = 0; i < group_count; ++i) {
                group_refs[i] = row_get_value(&ctx, query->group_by->items[i]);
            }
        }
        char *key = build_group_key(group_refs, group_count);
        if (!key) {
            free(group_refs);
            free_string_array(values, count);
            rc = 1;
            goto cleanup;
        }
        GroupEntry *entry = group_collection_find(&groups, key);
        if (!entry) {
            char **group_copies = copy_group_values(group_refs, group_count);
            if (group_count > 0 && !group_copies) {
                free(key);
                free(group_refs);
                free_string_array(values, count);
                rc = 1;
                goto cleanup;
            }
            entry = group_collection_add(&groups, key, group_copies, group_count, query);
            if (!entry) {
                free_string_array(group_copies, group_count);
                free(key);
                free(group_refs);
                free_string_array(values, count);
                rc = 1;
                goto cleanup;
            }
        }
        for (size_t i = 0; i < query->select_list->count; ++i) {
            SelectItem *item = query->select_list->items[i];
            if (item->type == SELECT_ITEM_AGGREGATE) {
                aggregate_state_add_row(entry->aggregate_states[i], item->aggregate, &ctx);
            }
        }
        for (size_t i = 0; i < query->having_aggregate_count; ++i) {
            aggregate_state_add_row(entry->having_states[i], query->having_aggregates[i], &ctx);
        }
        free(key);
        free(group_refs);
        free_string_array(values, count);
    }

    print_header(query, schema, true);

    CsvSchema group_schema = {0};
    if (has_group_by) {
        group_schema.names = query->group_by->items;
        group_schema.count = query->group_by->count;
    }
    DistinctTracker tracker = {0};
    OutputRows ordered_rows = {0};
    size_t emitted = 0;
    for (size_t i = 0; i < groups.count; ++i) {
        GroupEntry *entry = &groups.entries[i];
        bool include_row = true;
        if (query->having_clause) {
            RowContext group_ctx = { .schema = &group_schema, .values = entry->group_values };
            include_row = evaluate_boolean(query->having_clause, &group_ctx, query, entry);
        }
        if (!include_row) {
            continue;
        }
        if (!needs_sort && limit_reached(query, emitted)) {
            break;
        }
        char **row_values = calloc(query->select_list->count, sizeof(char *));
        if (!row_values) {
            rc = 1;
            break;
        }
        for (size_t j = 0; j < query->select_list->count; ++j) {
            SelectItem *item = query->select_list->items[j];
            if (item->type == SELECT_ITEM_COLUMN) {
                int idx = schema_column_index(&group_schema, item->column_name);
                if (idx >= 0 && entry->group_values) {
                    row_values[j] = dup_string(entry->group_values[idx]);
                } else {
                    row_values[j] = dup_string("");
                }
            } else if (item->type == SELECT_ITEM_AGGREGATE) {
                row_values[j] = aggregate_state_result(entry->aggregate_states[j]);
            }
        }
        if (query->distinct && distinct_tracker_check_and_add(&tracker, (const char **)row_values, query->select_list->count)) {
            free_string_array(row_values, query->select_list->count);
            continue;
        }
        if (needs_sort) {
            if (!output_rows_append(&ordered_rows, row_values)) {
                free_string_array(row_values, query->select_list->count);
                rc = 1;
                break;
            }
        } else {
            print_csv_row(row_values, query->select_list->count);
            free_string_array(row_values, query->select_list->count);
            emitted++;
        }
    }
    distinct_tracker_free(&tracker);
    if (needs_sort) {
        if (rc == 0) {
            rc = emit_sorted_rows(query, &ordered_rows, query->select_list->count, order_indexes);
        } else {
            output_rows_free(&ordered_rows, query->select_list->count);
        }
    }

cleanup:
    free(order_indexes);
    free(line);
    size_t stored_group_count = has_group_by ? query->group_by->count : 0;
    free_group_collection(&groups, query, stored_group_count);
    return rc;
}

int execute_query(Query *query) {
    if (!query || !query->select_list || !query->csv_path) {
        fprintf(stderr, "Incomplete query.\n");
        return 1;
    }
    FILE *fp = fopen(query->csv_path, "r");
    if (!fp) {
        perror("fopen");
        return 1;
    }
    char *line = NULL;
    size_t cap = 0;
    if (getline(&line, &cap, fp) == -1) {
        fprintf(stderr, "Empty CSV file.\n");
        fclose(fp);
        return 1;
    }
    char **header_values = NULL;
    size_t header_count = 0;
    if (parse_csv_line(line, &header_values, &header_count) != 0) {
        fprintf(stderr, "Failed to parse header row.\n");
        fclose(fp);
        free(line);
        return 1;
    }
    CsvSchema schema = { .count = header_count, .names = header_values };

    bool has_group_by = query->group_by && query->group_by->count > 0;
    bool has_aggregates = select_list_has_aggregate(query->select_list);
    if (query->having_clause && !has_group_by) {
        fprintf(stderr, "HAVING requires a GROUP BY clause.\n");
        free_string_array(header_values, header_count);
        free(line);
        fclose(fp);
        return 1;
    }
    bool aggregated_mode = has_group_by || has_aggregates;

    if (aggregated_mode && !validate_aggregated_select(query, has_group_by, has_aggregates)) {
        free_string_array(header_values, header_count);
        free(line);
        fclose(fp);
        return 1;
    }

    int rc;
    if (aggregated_mode) {
        rc = execute_grouped(query, &schema, fp, has_group_by);
    } else {
        rc = execute_simple(query, &schema, fp);
    }

    free_string_array(header_values, header_count);
    free(line);
    fclose(fp);
    return rc;
}
