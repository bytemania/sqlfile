%{
#include <stdlib.h>
#include <string.h>
#include "parser_support.h"
#include "csvsql.tab.h"

static char *dup_text(const char *text, size_t len) {
    char *copy = malloc(len + 1);
    if (!copy) {
        abort();
    }
    memcpy(copy, text, len);
    copy[len] = '\0';
    return copy;
}

static char *strip_quotes(const char *text) {
    size_t len = strlen(text);
    if (len < 2) {
        return dup_text(text, len);
    }
    return dup_text(text + 1, len - 2);
}
%}

%option noyywrap nodefault yylineno

%%
[ \t\r\n]+             ;
"--"[^\n]*            ;

"||"                  { return STRING_DELIM; }
","                   { return COMMA; }
"("                   { return LPAREN; }
")"                   { return RPAREN; }
"*"                   { return STAR; }
"="                   { return EQ; }
"<>"                  { return NEQ; }
"!="                  { return NEQ; }
"<="                  { return LTE; }
">="                  { return GTE; }
"<"                   { return LT; }
">"                   { return GT; }

(?i:select)            { return SELECT; }
(?i:from)              { return FROM; }
(?i:where)             { return WHERE; }
(?i:group)             { return GROUP; }
(?i:by)                { return BY; }
(?i:having)            { return HAVING; }
(?i:order)             { return ORDER; }
(?i:sum)               { return SUM; }
(?i:strcat)            { return STRCAT; }
(?i:count)             { return COUNT; }
(?i:as)                { return AS; }
(?i:and)               { return AND; }
(?i:or)                { return OR; }
(?i:not)               { return NOT; }
(?i:asc)               { return ASC; }
(?i:desc)              { return DESC; }
(?i:distinct)          { return DISTINCT; }
(?i:limit)             { return LIMIT; }

[0-9]+(\.[0-9]+)?     { yylval.number = strtod(yytext, NULL); return NUMERIC_LITERAL; }
'([^'\n\r])*'        { yylval.str = strip_quotes(yytext); return STRING_LITERAL; }
[a-zA-Z_][a-zA-Z0-9_]* { yylval.str = dup_text(yytext, yyleng); return IDENTIFIER; }

.                      { return yytext[0]; }
%%
