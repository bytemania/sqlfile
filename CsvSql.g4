grammar CsvSql;

query
    : selectStmt EOF
    ;

selectStmt
    : SELECT selectList FROM csvSource (WHERE booleanExpr)? (GROUP BY groupList aggregateTail?)?
    ;

selectList
    : STAR
    | selectItem (COMMA selectItem)*
    ;

selectItem
    : columnRef (AS alias)?
    | aggregateExpr (AS alias)?
    ;

aggregateExpr
    : SUM LPAREN columnRef RPAREN
    | STRCAT LPAREN columnRef (STRING_DELIM columnRef)* RPAREN
    ;

aggregateTail
    : havingClause?
    ;

havingClause
    : HAVING booleanExpr
    ;

groupList
    : columnRef (COMMA columnRef)*
    ;

booleanExpr
    : booleanTerm (OR booleanTerm)*
    ;

booleanTerm
    : booleanFactor (AND booleanFactor)*
    ;

booleanFactor
    : NOT booleanFactor
    | predicate
    ;

predicate
    : value comparator value
    | LPAREN booleanExpr RPAREN
    ;

value
    : columnRef
    | numericLiteral
    | stringLiteral
    ;

comparator
    : EQ
    | NEQ
    | LT
    | GT
    | LTE
    | GTE
    ;

csvSource
    : STRING_LITERAL
    ;

columnRef
    : IDENTIFIER
    ;

alias
    : IDENTIFIER
    ;

numericLiteral
    : NUMERIC_LITERAL
    ;

stringLiteral
    : STRING_LITERAL
    ;

SELECT: [sS][eE][lL][eE][cC][tT];
FROM: [fF][rR][oO][mM];
WHERE: [wW][hH][eE][rR][eE];
GROUP: [gG][rR][oO][uU][pP];
BY: [bB][yY];
HAVING: [hH][aA][vV][iI][nN][gG];
SUM: [sS][uU][mM];
STRCAT: [sS][tT][rR][cC][aA][tT];
AS: [aA][sS];
AND: [aA][nN][dD];
OR: [oO][rR];
NOT: [nN][oO][tT];

EQ: '=';
NEQ: '!=' | '<>';
LT: '<';
LTE: '<=';
GT: '>';
GTE: '>=';

STAR: '*';
COMMA: ',';
LPAREN: '(';
RPAREN: ')';
STRING_DELIM: '||';

STRING_LITERAL: '\'' (~['\r\n])* '\'';
NUMERIC_LITERAL: DIGIT+ (DOT DIGIT+)?;
fragment DOT: '.';
fragment DIGIT: [0-9];

IDENTIFIER
    : [a-zA-Z_] [a-zA-Z0-9_]*
    ;

WS: [ \t\r\n]+ -> skip;
COMMENT: '--' ~[\r\n]* -> skip;
