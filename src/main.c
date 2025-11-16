#include <stdio.h>
#include <stdlib.h>

#include "ast.h"
#include "executor.h"

int yyparse(void);
extern FILE *yyin;
extern Query *g_parsed_query;

static FILE *open_query_source(int argc, char **argv) {
    if (argc < 2) {
        return stdin;
    }
    FILE *file = fopen(argv[1], "r");
    if (!file) {
        perror("fopen");
        return NULL;
    }
    return file;
}

int main(int argc, char **argv) {
    FILE *source = open_query_source(argc, argv);
    if (!source) {
        return EXIT_FAILURE;
    }
    yyin = source;
    if (yyparse() != 0 || !g_parsed_query) {
        fprintf(stderr, "Failed to parse query.\n");
        if (source != stdin) {
            fclose(source);
        }
        return EXIT_FAILURE;
    }
    if (source != stdin) {
        fclose(source);
    }
    int rc = execute_query(g_parsed_query);
    free_query(g_parsed_query);
    return rc == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
