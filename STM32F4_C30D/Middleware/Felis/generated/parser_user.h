#line 59 "felis_expr.gram"
#include "felis_ast.h"
extern int Felis_TokenValue(const void *pToken);
#define PARSER_USER_TOKEN_VALUE(pToken) \
    Felis_TokenValue((const void *)(pToken))
#line 7 "parser_user.h"

/* 语义值类型：由文法的 %value_type 生成 */
typedef int FelisValue_T;
