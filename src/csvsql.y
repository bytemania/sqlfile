%{
#include <stdio.h>
#include <stdlib.h>
#include "parser_support.h"
extern int yylex(void);
void yyerror(const char *msg);

Query *g_parsed_query = NULL;

%}
%union {
    double number;
    char *str;
    ValueExpr *value_expr;
    BooleanExpr *bool_expr;
    ColumnList *column_list;
    AggregateExpr *aggregate_expr;
    SelectItem *select_item;
    SelectList *select_list;
    Query *query;
    GroupClauseHolder *group_clause;
    LimitClause limit_clause;
    OrderClauseHolder *order_clause;
    OrderItem *order_item;
    StrcatList *strcat_list;
    StrcatPart strcat_part;
    int flag;
    Comparator comparator;
}

%token SELECT FROM WHERE GROUP BY HAVING ORDER ASC DESC SUM STRCAT COUNT AS AND OR NOT LIMIT DISTINCT
%token EQ NEQ LT LTE GT GTE
%token STAR COMMA LPAREN RPAREN STRING_DELIM
%token <str> IDENTIFIER STRING_LITERAL
%token <number> NUMERIC_LITERAL
%type <query> selectStmt
%type <select_list> selectList selectItems
%type <select_item> selectItem
%type <aggregate_expr> aggregateExpr
%type <column_list> groupList
%type <bool_expr> booleanExpr booleanTerm booleanFactor predicate havingClause whereClause aggregateTail havingExpr havingTerm havingFactor havingPredicate
%type <value_expr> value stringLiteral numericLiteral
%type <value_expr> havingValue
%type <str> columnRef csvSource alias aliasOpt
%type <group_clause> groupClause
%type <comparator> comparator
%type <limit_clause> limitClause
%type <flag> distinctClause
%type <order_clause> orderClause orderList
%type <order_item> orderItem
%type <flag> orderDirection
%type <strcat_list> strcatList
%type <strcat_part> strcatValue

%%

query
    : selectStmt { g_parsed_query = $1; }
    ;

selectStmt
    : SELECT distinctClause selectList FROM csvSource whereClause groupClause orderClause limitClause
      {
          ColumnList *group_cols = NULL;
          BooleanExpr *having = NULL;
          if ($7) {
              group_cols = $7->columns;
              having = $7->having;
              free($7);
          }
          OrderClauseHolder *order_holder = $8;
          OrderItem **order_items = NULL;
          size_t order_count = 0;
          if (order_holder) {
              order_items = order_holder->items;
              order_count = order_holder->count;
              free(order_holder);
          }
          $$ = query_create($3, $5, $6, group_cols, having, order_items, order_count, $2 != 0, $9.has_limit, $9.value);
      }
    ;

whereClause
    : /* empty */ { $$ = NULL; }
    | WHERE booleanExpr { $$ = $2; }
    ;

groupClause
    : /* empty */ { $$ = NULL; }
    | GROUP BY groupList aggregateTail
      {
          GroupClauseHolder *holder = calloc(1, sizeof(GroupClauseHolder));
          if (!holder) { abort(); }
          holder->columns = $3;
          holder->having = $4;
          $$ = holder;
      }
    ;

aggregateTail
    : /* empty */ { $$ = NULL; }
    | havingClause { $$ = $1; }
    ;

havingClause
    : HAVING havingExpr { $$ = $2; }
    ;

selectList
    : STAR { $$ = select_list_star(); }
    | selectItems { $$ = $1; }
    ;

selectItems
    : selectItem { $$ = select_list_from_items($1); }
    | selectItems COMMA selectItem { $$ = select_list_append($1, $3); }
    ;

selectItem
    : columnRef aliasOpt { $$ = select_item_column($1, $2); }
    | aggregateExpr aliasOpt { $$ = select_item_aggregate($1, $2); }
    ;

aliasOpt
    : /* empty */ { $$ = NULL; }
    | AS alias { $$ = $2; }
    | alias { $$ = $1; }
    ;

alias
    : IDENTIFIER { $$ = $1; }
    ;

aggregateExpr
    : SUM LPAREN columnRef RPAREN { $$ = aggregate_sum($3); }
    | STRCAT LPAREN strcatList RPAREN { $$ = aggregate_strcat($3); }
    | COUNT LPAREN STAR RPAREN { $$ = aggregate_count(NULL, true); }
    | COUNT LPAREN columnRef RPAREN
      {
          ColumnList *columns = column_list_create($3);
          $$ = aggregate_count(columns, false);
      }
    ;

strcatList
    : strcatValue { $$ = strcat_list_create($1); }
    | strcatList STRING_DELIM strcatValue { $$ = strcat_list_append($1, $3); }
    ;

strcatValue
    : columnRef { $$ = strcat_part_column($1); }
    | STRING_LITERAL { $$ = strcat_part_literal($1); }
    ;

groupList
    : columnRef { $$ = column_list_create($1); }
    | groupList COMMA columnRef { $$ = column_list_append($1, $3); }
    ;

booleanExpr
    : booleanTerm
    | booleanExpr OR booleanTerm { $$ = boolean_expr_binary(BOOL_OR, $1, $3); }
    ;

booleanTerm
    : booleanFactor
    | booleanTerm AND booleanFactor { $$ = boolean_expr_binary(BOOL_AND, $1, $3); }
    ;

booleanFactor
    : NOT booleanFactor { $$ = boolean_expr_not($2); }
    | predicate
    ;

predicate
    : value comparator value { $$ = boolean_expr_predicate($1, $2, $3); }
    | LPAREN booleanExpr RPAREN { $$ = $2; }
    ;

value
    : columnRef { $$ = value_expr_column($1); }
    | numericLiteral { $$ = $1; }
    | stringLiteral { $$ = $1; }
    ;

numericLiteral
    : NUMERIC_LITERAL { $$ = value_expr_number($1); }
    ;

stringLiteral
    : STRING_LITERAL { $$ = value_expr_string($1); }
    ;

columnRef
    : IDENTIFIER { $$ = $1; }
    ;

csvSource
    : STRING_LITERAL { $$ = $1; }
    ;

comparator
    : EQ { $$ = COMPARATOR_EQ; }
    | NEQ { $$ = COMPARATOR_NEQ; }
    | LT { $$ = COMPARATOR_LT; }
    | LTE { $$ = COMPARATOR_LTE; }
    | GT { $$ = COMPARATOR_GT; }
    | GTE { $$ = COMPARATOR_GTE; }
    ;

limitClause
    : /* empty */
      {
          $$.has_limit = false;
          $$.value = 0;
      }
    | LIMIT NUMERIC_LITERAL
      {
          if ($2 < 0) {
              yyerror("LIMIT must be non-negative");
              YYERROR;
          }
          size_t limit_value = (size_t)$2;
          if ((double)limit_value != $2) {
              yyerror("LIMIT must be an integer value");
              YYERROR;
          }
          $$.has_limit = true;
          $$.value = limit_value;
    }
    ;

distinctClause
    : /* empty */ { $$ = 0; }
    | DISTINCT { $$ = 1; }
    ;

orderClause
    : /* empty */ { $$ = NULL; }
    | ORDER BY orderList { $$ = $3; }
    ;

orderList
    : orderItem
      {
          OrderClauseHolder *holder = calloc(1, sizeof(OrderClauseHolder));
          if (!holder) { abort(); }
          holder->count = 1;
          holder->items = calloc(1, sizeof(OrderItem *));
          if (!holder->items) { abort(); }
          holder->items[0] = $1;
          $$ = holder;
      }
    | orderList COMMA orderItem
      {
          OrderClauseHolder *holder = $1;
          OrderItem **items = realloc(holder->items, sizeof(OrderItem *) * (holder->count + 1));
          if (!items) { abort(); }
          holder->items = items;
          holder->items[holder->count++] = $3;
          $$ = holder;
      }
    ;

orderItem
    : columnRef orderDirection { $$ = order_item_create($1, $2 != 0); }
    ;

orderDirection
    : /* empty */ { $$ = 1; }
    | ASC { $$ = 1; }
    | DESC { $$ = 0; }
    ;

havingExpr
    : havingTerm
    | havingExpr OR havingTerm { $$ = boolean_expr_binary(BOOL_OR, $1, $3); }
    ;

havingTerm
    : havingFactor
    | havingTerm AND havingFactor { $$ = boolean_expr_binary(BOOL_AND, $1, $3); }
    ;

havingFactor
    : NOT havingFactor { $$ = boolean_expr_not($2); }
    | havingPredicate
    ;

havingPredicate
    : havingValue comparator havingValue { $$ = boolean_expr_predicate($1, $2, $3); }
    | LPAREN havingExpr RPAREN { $$ = $2; }
    ;

havingValue
    : value { $$ = $1; }
    | aggregateExpr { $$ = value_expr_aggregate($1); }
    ;

%%

void yyerror(const char *msg) {
    fprintf(stderr, "Parse error: %s\n", msg);
}
