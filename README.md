# CSV SQL Grammar

The `CsvSql.g4` ANTLR4 grammar defines a compact SQL dialect for querying CSV data with the following goals:

- Only two literal types are supported: double-precision numbers and strings.
- Scalar expressions are limited to column references, numeric literals, and string literals.
- Aggregations are constrained to `SUM(column)` for numeric inputs and `STRCAT(column ...)` for concatenating string columns inside a `GROUP BY`.

## Supported syntax

```
SELECT select_list
FROM 'path/to/data.csv'
[WHERE <boolean predicate>]
[GROUP BY col1, col2 [HAVING <boolean predicate>]]
[ORDER BY col [ASC|DESC] [, ...]]
[LIMIT <positive integer>]
```

### Select list
- Individual columns (`identifier [AS alias]`).
- `SUM(column)` or `STRCAT(column [|| column ...])` optionally aliased.
- `*` to project all columns.
- Prefix with `DISTINCT` to remove duplicate result rows.

### Predicates
- Comparisons: `=`, `!=`, `<>`, `<`, `<=`, `>`, `>=`.
- Boolean operators: `NOT`, `AND`, `OR`.
- Parentheses for grouping.

### Literals
- Numeric literals use the form `123` or `123.45` (no exponent yet).
- String literals are single-quoted: `'hello'`.

### Aggregates
- `SUM(col)` expects numeric input.
- `COUNT(*)` or `COUNT(col)` counts rows (empty string values are skipped for the column form).
- `STRCAT(col || other_col || 'literal')` concatenates column values and string literals in evaluation order.

### Having
- `HAVING` accepts the same predicate syntax as `WHERE` but also allows aggregate expressions like `SUM(col) > 5`. A `GROUP BY` clause is required when using `HAVING`.

### Ordering
- `ORDER BY col [ASC|DESC]` sorts the final result set (after `DISTINCT` and before `LIMIT`). Multiple columns can be chained with commas; direction defaults to ascending.

### Limit
- `LIMIT n` restricts the number of output rows returned (header rows are always printed).

## Example

```
SELECT city,
       STRCAT(first_name || ' ' || last_name) AS group_names,
       SUM(total_due) AS total_due
FROM 'people.csv'
WHERE total_due > 0 AND city = 'Lisbon'
GROUP BY city
HAVING SUM(total_due) > 1000
```

Use the generated parser/lexer from `CsvSql.g4` with ANTLR4 (or any compatible runtime) to turn these queries into an AST that can then be executed against CSV data.

## Command-line executable (Flex/Bison)

This repository also contains a Flex/Bison implementation that produces a runnable CLI which can parse the grammar above and evaluate queries against CSV files locally.

### Building

```
make
```

This generates the parser/lexer sources under `build/` and produces the `csvsql` binary in the repo root.

### Running

You can pass a SQL file path as the first argument or pipe a query through stdin:

```
./csvsql query.sql

echo "SELECT * FROM 'data.csv' WHERE total_due > 0" | ./csvsql
```

Results are emitted as CSV to stdout. Currently only `SUM` and `STRCAT` aggregations, `SELECT *`, column projection, basic `WHERE`, and the optional `GROUP BY ... HAVING ...` flow described earlier are supported. The CSV reader understands simple comma-delimited files with optional double-quoted values.

### Sample queries (using `sample_data.csv`)

```
# Top three cities by total_due for rows over 100, with concatenated names
./csvsql <<'EOF'
SELECT DISTINCT city,
       SUM(total_due) AS total_due,
       STRCAT(first_name || ' ' || last_name) AS customers
FROM 'sample_data.csv'
WHERE total_due > 100
GROUP BY city
HAVING SUM(total_due) > 1500
ORDER BY total_due DESC
LIMIT 3
EOF

# Deduplicated city list sorted descending
echo "SELECT DISTINCT city FROM 'sample_data.csv' ORDER BY city DESC LIMIT 5" | ./csvsql

# Count of invoices per city
echo "SELECT city, COUNT(*) FROM 'sample_data.csv' GROUP BY city ORDER BY COUNT(*) DESC" | ./csvsql
```
