/**
 * @file felis_compat.h
 * @brief 旧 API 向后兼容映射：旧 sh_/Shx_ 前缀符号统一映射到
 *        Felis 命名。仅编译旧源码时引入本头文件；新代码应直接
 *        使用 FL_/Felis_ 前缀名称。
 */
#ifndef FELIS_COMPAT_H
#define FELIS_COMPAT_H

#ifndef SHELL_FLOAT_T
#define SHELL_FLOAT_T FELIS_FLOAT_T
#endif
#ifndef SHELL_INT_ADD
#define SHELL_INT_ADD FELIS_INT_ADD
#endif
#ifndef SHELL_INT_AND
#define SHELL_INT_AND FELIS_INT_AND
#endif
#ifndef SHELL_INT_DIV
#define SHELL_INT_DIV FELIS_INT_DIV
#endif
#ifndef SHELL_INT_FROM_I32
#define SHELL_INT_FROM_I32 FELIS_INT_FROM_I32
#endif
#ifndef SHELL_INT_GE
#define SHELL_INT_GE FELIS_INT_GE
#endif
#ifndef SHELL_INT_GT
#define SHELL_INT_GT FELIS_INT_GT
#endif
#ifndef SHELL_INT_ISZERO
#define SHELL_INT_ISZERO FELIS_INT_ISZERO
#endif
#ifndef SHELL_INT_LE
#define SHELL_INT_LE FELIS_INT_LE
#endif
#ifndef SHELL_INT_LT
#define SHELL_INT_LT FELIS_INT_LT
#endif
#ifndef SHELL_INT_MOD
#define SHELL_INT_MOD FELIS_INT_MOD
#endif
#ifndef SHELL_INT_MUL
#define SHELL_INT_MUL FELIS_INT_MUL
#endif
#ifndef SHELL_INT_NEG
#define SHELL_INT_NEG FELIS_INT_NEG
#endif
#ifndef SHELL_INT_NOT
#define SHELL_INT_NOT FELIS_INT_NOT
#endif
#ifndef SHELL_INT_OR
#define SHELL_INT_OR FELIS_INT_OR
#endif
#ifndef SHELL_INT_SUB
#define SHELL_INT_SUB FELIS_INT_SUB
#endif
#ifndef SHELL_INT_T
#define SHELL_INT_T FELIS_INT_T
#endif
#ifndef SHELL_INT_TO_I32
#define SHELL_INT_TO_I32 FELIS_INT_TO_I32
#endif
#ifndef SHN_ARG
#define SHN_ARG FELISN_ARG
#endif
#ifndef SHN_ARRAY
#define SHN_ARRAY FELISN_ARRAY
#endif
#ifndef SHN_BIN
#define SHN_BIN FELISN_BIN
#endif
#ifndef SHN_CALL
#define SHN_CALL FELISN_CALL
#endif
#ifndef SHN_DICT
#define SHN_DICT FELISN_DICT
#endif
#ifndef SHN_FLOAT
#define SHN_FLOAT FELISN_FLOAT
#endif
#ifndef SHN_INDEX
#define SHN_INDEX FELISN_INDEX
#endif
#ifndef SHN_INT
#define SHN_INT FELISN_INT
#endif
#ifndef SHN_KV
#define SHN_KV FELISN_KV
#endif
#ifndef SHN_METHOD
#define SHN_METHOD FELISN_METHOD
#endif
#ifndef SHN_NIL
#define SHN_NIL FELISN_NIL
#endif
#ifndef SHN_STR
#define SHN_STR FELISN_STR
#endif
#ifndef SHN_TRY
#define SHN_TRY FELISN_TRY
#endif
#ifndef SHN_TUPLE
#define SHN_TUPLE FELISN_TUPLE
#endif
#ifndef SHN_UNARY
#define SHN_UNARY FELISN_UNARY
#endif
#ifndef SHN_VAR
#define SHN_VAR FELISN_VAR
#endif
#ifndef SHOP_ADD
#define SHOP_ADD FELISOP_ADD
#endif
#ifndef SHOP_AND
#define SHOP_AND FELISOP_AND
#endif
#ifndef SHOP_BAND
#define SHOP_BAND FELISOP_BAND
#endif
#ifndef SHOP_BNOT
#define SHOP_BNOT FELISOP_BNOT
#endif
#ifndef SHOP_BOR
#define SHOP_BOR FELISOP_BOR
#endif
#ifndef SHOP_DIV
#define SHOP_DIV FELISOP_DIV
#endif
#ifndef SHOP_EQ
#define SHOP_EQ FELISOP_EQ
#endif
#ifndef SHOP_GE
#define SHOP_GE FELISOP_GE
#endif
#ifndef SHOP_GT
#define SHOP_GT FELISOP_GT
#endif
#ifndef SHOP_IDIV
#define SHOP_IDIV FELISOP_IDIV
#endif
#ifndef SHOP_LE
#define SHOP_LE FELISOP_LE
#endif
#ifndef SHOP_LT
#define SHOP_LT FELISOP_LT
#endif
#ifndef SHOP_MOD
#define SHOP_MOD FELISOP_MOD
#endif
#ifndef SHOP_MUL
#define SHOP_MUL FELISOP_MUL
#endif
#ifndef SHOP_NE
#define SHOP_NE FELISOP_NE
#endif
#ifndef SHOP_NEG
#define SHOP_NEG FELISOP_NEG
#endif
#ifndef SHOP_NOT
#define SHOP_NOT FELISOP_NOT
#endif
#ifndef SHOP_OR
#define SHOP_OR FELISOP_OR
#endif
#ifndef SHOP_SUB
#define SHOP_SUB FELISOP_SUB
#endif
#ifndef SHV_ARRAY
#define SHV_ARRAY FELISV_ARRAY
#endif
#ifndef SHV_DICT
#define SHV_DICT FELISV_DICT
#endif
#ifndef SHV_FLOAT
#define SHV_FLOAT FELISV_FLOAT
#endif
#ifndef SHV_INT
#define SHV_INT FELISV_INT
#endif
#ifndef SHV_NIL
#define SHV_NIL FELISV_NIL
#endif
#ifndef SHV_SET
#define SHV_SET FELISV_SET
#endif
#ifndef SHV_STR
#define SHV_STR FELISV_STR
#endif
#ifndef SHV_TUPLE
#define SHV_TUPLE FELISV_TUPLE
#endif
#ifndef SH_AST_MAX
#define SH_AST_MAX FL_AST_MAX
#endif
#ifndef SH_AST_OPNAMELEN
#define SH_AST_OPNAMELEN FL_AST_OPNAMELEN
#endif
#ifndef SH_AST_VARNAME
#define SH_AST_VARNAME FL_AST_VARNAME
#endif
#ifndef SH_BLOCK_BUF_SIZE
#define SH_BLOCK_BUF_SIZE FL_BLOCK_BUF_SIZE
#endif
#ifndef SH_BLOCK_MAX_LINES
#define SH_BLOCK_MAX_LINES FL_BLOCK_MAX_LINES
#endif
#ifndef SH_CALL_MAX
#define SH_CALL_MAX FL_CALL_MAX
#endif
#ifndef SH_CFRAME_MAX
#define SH_CFRAME_MAX FL_CFRAME_MAX
#endif
#ifndef SH_CFUNC_ENTRY_DEFINED
#define SH_CFUNC_ENTRY_DEFINED FL_CFUNC_ENTRY_DEFINED
#endif
#ifndef SH_CFUNC_SLOTS
#define SH_CFUNC_SLOTS FL_CFUNC_SLOTS
#endif
#ifndef SH_CFUNC_T_DEFINED
#define SH_CFUNC_T_DEFINED FL_CFUNC_T_DEFINED
#endif
#ifndef SH_CHECK_DEPTH_MAX
#define SH_CHECK_DEPTH_MAX FL_CHECK_DEPTH_MAX
#endif
#ifndef SH_CHECK_VARS
#define SH_CHECK_VARS FL_CHECK_VARS
#endif
#ifndef SH_CMD_MAX
#define SH_CMD_MAX FL_CMD_MAX
#endif
#ifndef SH_COM_COUNT
#define SH_COM_COUNT FL_COM_COUNT
#endif
#ifndef SH_Check
#define SH_Check FL_Check
#endif
#ifndef SH_DECL_MAX
#define SH_DECL_MAX FL_DECL_MAX
#endif
#ifndef SH_DeclareVar
#define SH_DeclareVar FL_DeclareVar
#endif
#ifndef SH_Execute
#define SH_Execute FL_Execute
#endif
#ifndef SH_FUNC_BODY
#define SH_FUNC_BODY FL_FUNC_BODY
#endif
#ifndef SH_FUNC_MAX
#define SH_FUNC_MAX FL_FUNC_MAX
#endif
#ifndef SH_FUNC_NAME
#define SH_FUNC_NAME FL_FUNC_NAME
#endif
#ifndef SH_FUNC_PARAMS
#define SH_FUNC_PARAMS FL_FUNC_PARAMS
#endif
#ifndef SH_GetStatus
#define SH_GetStatus FL_GetStatus
#endif
#ifndef SH_HASH_MIN_CAP
#define SH_HASH_MIN_CAP FL_HASH_MIN_CAP
#endif
#ifndef SH_I_LHS
#define SH_I_LHS FL_I_LHS
#endif
#ifndef SH_I_TEXT
#define SH_I_TEXT FL_I_TEXT
#endif
#ifndef SH_Init
#define SH_Init FL_Init
#endif
#ifndef SH_Input
#define SH_Input FL_Input
#endif
#ifndef SH_LOOP_ITER_MAX
#define SH_LOOP_ITER_MAX FL_LOOP_ITER_MAX
#endif
#ifndef SH_MOD_DEPTH_MAX
#define SH_MOD_DEPTH_MAX FL_MOD_DEPTH_MAX
#endif
#ifndef SH_MOD_EXPAND_SIZE
#define SH_MOD_EXPAND_SIZE FL_MOD_EXPAND_SIZE
#endif
#ifndef SH_MOD_TMP
#define SH_MOD_TMP FL_MOD_TMP
#endif
#ifndef SH_MemAlloc
#define SH_MemAlloc FL_MemAlloc
#endif
#ifndef SH_MemFree
#define SH_MemFree FL_MemFree
#endif
#ifndef SH_MemSet
#define SH_MemSet FL_MemSet
#endif
#ifndef SH_MemUsePool
#define SH_MemUsePool FL_MemUsePool
#endif
#ifndef SH_NEST_MAX
#define SH_NEST_MAX FL_NEST_MAX
#endif
#ifndef SH_PROG_MAX
#define SH_PROG_MAX FL_PROG_MAX
#endif
#ifndef SH_RegisterCFuncs
#define SH_RegisterCFuncs FL_RegisterCFuncs
#endif
#ifndef SH_RegisterCommand
#define SH_RegisterCommand FL_RegisterCommand
#endif
#ifndef SH_SLOT_DEL
#define SH_SLOT_DEL FL_SLOT_DEL
#endif
#ifndef SH_SLOT_EMPTY
#define SH_SLOT_EMPTY FL_SLOT_EMPTY
#endif
#ifndef SH_SLOT_USED
#define SH_SLOT_USED FL_SLOT_USED
#endif
#ifndef SH_SetCheckEnabled
#define SH_SetCheckEnabled FL_SetCheckEnabled
#endif
#ifndef SH_SetSystemInt
#define SH_SetSystemInt FL_SetSystemInt
#endif
#ifndef SH_SetSystemValue
#define SH_SetSystemValue FL_SetSystemValue
#endif
#ifndef SH_TIMER_COUNT
#define SH_TIMER_COUNT FL_TIMER_COUNT
#endif
#ifndef SH_TIMER_SRC_SIZE
#define SH_TIMER_SRC_SIZE FL_TIMER_SRC_SIZE
#endif
#ifndef SH_TimerClear
#define SH_TimerClear FL_TimerClear
#endif
#ifndef SH_TimerTick
#define SH_TimerTick FL_TimerTick
#endif
#ifndef SH_VAR_COUNT
#define SH_VAR_COUNT FL_VAR_COUNT
#endif
#ifndef ShA_Alloc
#define ShA_Alloc FLA_Alloc
#endif
#ifndef ShA_Arg
#define ShA_Arg FLA_Arg
#endif
#ifndef ShA_Array
#define ShA_Array FLA_Array
#endif
#ifndef ShA_Bin
#define ShA_Bin FLA_Bin
#endif
#ifndef ShA_Call
#define ShA_Call FLA_Call
#endif
#ifndef ShA_Dict
#define ShA_Dict FLA_Dict
#endif
#ifndef ShA_Float
#define ShA_Float FLA_Float
#endif
#ifndef ShA_Get
#define ShA_Get FLA_Get
#endif
#ifndef ShA_Index
#define ShA_Index FLA_Index
#endif
#ifndef ShA_Int
#define ShA_Int FLA_Int
#endif
#ifndef ShA_KV
#define ShA_KV FLA_KV
#endif
#ifndef ShA_Mark
#define ShA_Mark FLA_Mark
#endif
#ifndef ShA_Method
#define ShA_Method FLA_Method
#endif
#ifndef ShA_Nil
#define ShA_Nil FLA_Nil
#endif
#ifndef ShA_OpText
#define ShA_OpText FLA_OpText
#endif
#ifndef ShA_Reset
#define ShA_Reset FLA_Reset
#endif
#ifndef ShA_ResetTo
#define ShA_ResetTo FLA_ResetTo
#endif
#ifndef ShA_Str
#define ShA_Str FLA_Str
#endif
#ifndef ShA_Str_n
#define ShA_Str_n FLA_Str_n
#endif
#ifndef ShA_Try
#define ShA_Try FLA_Try
#endif
#ifndef ShA_Tuple
#define ShA_Tuple FLA_Tuple
#endif
#ifndef ShA_Unary
#define ShA_Unary FLA_Unary
#endif
#ifndef ShA_Var
#define ShA_Var FLA_Var
#endif
#ifndef ShArray_T
#define ShArray_T FLArray_T
#endif
#ifndef ShDict_T
#define ShDict_T FLDict_T
#endif
#ifndef ShSet_T
#define ShSet_T FLSet_T
#endif
#ifndef ShStr_Empty
#define ShStr_Empty FLStr_Empty
#endif
#ifndef ShStr_Hash
#define ShStr_Hash FLStr_Hash
#endif
#ifndef ShStr_New
#define ShStr_New FLStr_New
#endif
#ifndef ShStr_Release
#define ShStr_Release FLStr_Release
#endif
#ifndef ShStr_Retain
#define ShStr_Retain FLStr_Retain
#endif
#ifndef ShStr_T
#define ShStr_T FLStr_T
#endif
#ifndef ShTuple_T
#define ShTuple_T FLTuple_T
#endif
#ifndef ShVal_ArrayPush
#define ShVal_ArrayPush FLVal_ArrayPush
#endif
#ifndef ShVal_ArraySetAt
#define ShVal_ArraySetAt FLVal_ArraySetAt
#endif
#ifndef ShVal_Clear
#define ShVal_Clear FLVal_Clear
#endif
#ifndef ShVal_Copy
#define ShVal_Copy FLVal_Copy
#endif
#ifndef ShVal_DictDel
#define ShVal_DictDel FLVal_DictDel
#endif
#ifndef ShVal_DictGet
#define ShVal_DictGet FLVal_DictGet
#endif
#ifndef ShVal_DictHas
#define ShVal_DictHas FLVal_DictHas
#endif
#ifndef ShVal_DictSet
#define ShVal_DictSet FLVal_DictSet
#endif
#ifndef ShVal_Equal
#define ShVal_Equal FLVal_Equal
#endif
#ifndef ShVal_Index
#define ShVal_Index FLVal_Index
#endif
#ifndef ShVal_IndexSet
#define ShVal_IndexSet FLVal_IndexSet
#endif
#ifndef ShVal_MakeArray
#define ShVal_MakeArray FLVal_MakeArray
#endif
#ifndef ShVal_MakeDict
#define ShVal_MakeDict FLVal_MakeDict
#endif
#ifndef ShVal_MakeNil
#define ShVal_MakeNil FLVal_MakeNil
#endif
#ifndef ShVal_MakeSet
#define ShVal_MakeSet FLVal_MakeSet
#endif
#ifndef ShVal_MakeTuple
#define ShVal_MakeTuple FLVal_MakeTuple
#endif
#ifndef ShVal_Method
#define ShVal_Method FLVal_Method
#endif
#ifndef ShVal_ReleaseContainer
#define ShVal_ReleaseContainer FLVal_ReleaseContainer
#endif
#ifndef ShVal_Reset
#define ShVal_Reset FLVal_Reset
#endif
#ifndef ShVal_SetAdd
#define ShVal_SetAdd FLVal_SetAdd
#endif
#ifndef ShVal_SetDel
#define ShVal_SetDel FLVal_SetDel
#endif
#ifndef ShVal_SetHas
#define ShVal_SetHas FLVal_SetHas
#endif
#ifndef ShVal_SetStr
#define ShVal_SetStr FLVal_SetStr
#endif
#ifndef ShVal_T
#define ShVal_T FLVal_T
#endif
#ifndef ShVal_ToStr
#define ShVal_ToStr FLVal_ToStr
#endif
#ifndef ShVal_Truthy
#define ShVal_Truthy FLVal_Truthy
#endif
#ifndef ShVal_TupleSetAt
#define ShVal_TupleSetAt FLVal_TupleSetAt
#endif
#ifndef ShxCallFn
#define ShxCallFn FelisCallFn
#endif
#ifndef ShxCheckCallFn
#define ShxCheckCallFn FelisCheckCallFn
#endif
#ifndef ShxCheckVarFn
#define ShxCheckVarFn FelisCheckVarFn
#endif
#ifndef ShxCommit
#define ShxCommit FelisCommit
#endif
#ifndef ShxCommitList
#define ShxCommitList FelisCommitList
#endif
#ifndef ShxCtx_T
#define ShxCtx_T FelisCtx_T
#endif
#ifndef ShxErrorFormatter
#define ShxErrorFormatter FelisErrorFormatter
#endif
#ifndef ShxErrorSinkFn
#define ShxErrorSinkFn FelisErrorSinkFn
#endif
#ifndef ShxError_T
#define ShxError_T FelisError_T
#endif
#ifndef ShxFuncExistsFn
#define ShxFuncExistsFn FelisFuncExistsFn
#endif
#ifndef ShxLRStack_T
#define ShxLRStack_T FelisLRStack_T
#endif
#ifndef ShxLexDfa_T
#define ShxLexDfa_T FelisLexDfa_T
#endif
#ifndef ShxLexRule_T
#define ShxLexRule_T FelisLexRule_T
#endif
#ifndef ShxLocation
#define ShxLocation FelisLocation
#endif
#ifndef ShxTokenType_T
#define ShxTokenType_T FelisTokenType_T
#endif
#ifndef ShxToken_T
#define ShxToken_T FelisToken_T
#endif
#ifndef ShxValueData_T
#define ShxValueData_T FelisValueData_T
#endif
#ifndef ShxValue_T
#define ShxValue_T FelisValue_T
#endif
#ifndef ShxVarRead_T
#define ShxVarRead_T FelisVarRead_T
#endif
#ifndef Shx_AdjustStatus
#define Shx_AdjustStatus Felis_AdjustStatus
#endif
#ifndef Shx_Advance
#define Shx_Advance Felis_Advance
#endif
#ifndef Shx_AdvanceWindow
#define Shx_AdvanceWindow Felis_AdvanceWindow
#endif
#ifndef Shx_ApplyBinary
#define Shx_ApplyBinary Felis_ApplyBinary
#endif
#ifndef Shx_BuildErrorContext
#define Shx_BuildErrorContext Felis_BuildErrorContext
#endif
#ifndef Shx_CheckExpr
#define Shx_CheckExpr Felis_CheckExpr
#endif
#ifndef Shx_ClearCFuncs
#define Shx_ClearCFuncs Felis_ClearCFuncs
#endif
#ifndef Shx_ClearErrors
#define Shx_ClearErrors Felis_ClearErrors
#endif
#ifndef Shx_CommitAppend
#define Shx_CommitAppend Felis_CommitAppend
#endif
#ifndef Shx_CurrentLocation
#define Shx_CurrentLocation Felis_CurrentLocation
#endif
#ifndef Shx_CurrentTokenText
#define Shx_CurrentTokenText Felis_CurrentTokenText
#endif
#ifndef Shx_Eval
#define Shx_Eval Felis_Eval
#endif
#ifndef Shx_EvalBinary
#define Shx_EvalBinary Felis_EvalBinary
#endif
#ifndef Shx_EvalNode
#define Shx_EvalNode Felis_EvalNode
#endif
#ifndef Shx_FillLookaheadWindow
#define Shx_FillLookaheadWindow Felis_FillLookaheadWindow
#endif
#ifndef Shx_FindCFunc
#define Shx_FindCFunc Felis_FindCFunc
#endif
#ifndef Shx_FindLookaheadColumn
#define Shx_FindLookaheadColumn Felis_FindLookaheadColumn
#endif
#ifndef Shx_FreeCommits
#define Shx_FreeCommits Felis_FreeCommits
#endif
#ifndef Shx_GetCommits
#define Shx_GetCommits Felis_GetCommits
#endif
#ifndef Shx_GetError
#define Shx_GetError Felis_GetError
#endif
#ifndef Shx_GetErrorCount
#define Shx_GetErrorCount Felis_GetErrorCount
#endif
#ifndef Shx_GetLastError
#define Shx_GetLastError Felis_GetLastError
#endif
#ifndef Shx_GetLastRegexResult
#define Shx_GetLastRegexResult Felis_GetLastRegexResult
#endif
#ifndef Shx_HasCFunc
#define Shx_HasCFunc Felis_HasCFunc
#endif
#ifndef Shx_IsSyncToken
#define Shx_IsSyncToken Felis_IsSyncToken
#endif
#ifndef Shx_LRCanShiftSyncToken
#define Shx_LRCanShiftSyncToken Felis_LRCanShiftSyncToken
#endif
#ifndef Shx_LRDiscardTop
#define Shx_LRDiscardTop Felis_LRDiscardTop
#endif
#ifndef Shx_LRPanicReduce
#define Shx_LRPanicReduce Felis_LRPanicReduce
#endif
#ifndef Shx_LRPush
#define Shx_LRPush Felis_LRPush
#endif
#ifndef Shx_LRRecover
#define Shx_LRRecover Felis_LRRecover
#endif
#ifndef Shx_LRReduce
#define Shx_LRReduce Felis_LRReduce
#endif
#ifndef Shx_LRShift
#define Shx_LRShift Felis_LRShift
#endif
#ifndef Shx_LexDfaMatch
#define Shx_LexDfaMatch Felis_LexDfaMatch
#endif
#ifndef Shx_LexDfaMatchEx
#define Shx_LexDfaMatchEx Felis_LexDfaMatchEx
#endif
#ifndef Shx_LexDfaMatchLength
#define Shx_LexDfaMatchLength Felis_LexDfaMatchLength
#endif
#ifndef Shx_LexNext
#define Shx_LexNext Felis_LexNext
#endif
#ifndef Shx_LexRuleHit
#define Shx_LexRuleHit Felis_LexRuleHit
#endif
#ifndef Shx_LookaheadCode
#define Shx_LookaheadCode Felis_LookaheadCode
#endif
#ifndef Shx_LookupWindowAction
#define Shx_LookupWindowAction Felis_LookupWindowAction
#endif
#ifndef Shx_LrYyClearIn
#define Shx_LrYyClearIn Felis_LrYyClearIn
#endif
#ifndef Shx_LrYyErrOk
#define Shx_LrYyErrOk Felis_LrYyErrOk
#endif
#ifndef Shx_ParseLoopLR
#define Shx_ParseLoopLR Felis_ParseLoopLR
#endif
#ifndef Shx_ReadChar
#define Shx_ReadChar Felis_ReadChar
#endif
#ifndef Shx_RegisterCFunc
#define Shx_RegisterCFunc Felis_RegisterCFunc
#endif
#ifndef Shx_RegisterCFuncTable
#define Shx_RegisterCFuncTable Felis_RegisterCFuncTable
#endif
#ifndef Shx_ResetRegexResult
#define Shx_ResetRegexResult Felis_ResetRegexResult
#endif
#ifndef Shx_ReverseArgs
#define Shx_ReverseArgs Felis_ReverseArgs
#endif
#ifndef Shx_Run
#define Shx_Run Felis_Run
#endif
#ifndef Shx_RunText
#define Shx_RunText Felis_RunText
#endif
#ifndef Shx_SetCallHandler
#define Shx_SetCallHandler Felis_SetCallHandler
#endif
#ifndef Shx_SetError
#define Shx_SetError Felis_SetError
#endif
#ifndef Shx_SetErrorFormatter
#define Shx_SetErrorFormatter Felis_SetErrorFormatter
#endif
#ifndef Shx_SetErrorSink
#define Shx_SetErrorSink Felis_SetErrorSink
#endif
#ifndef Shx_SetExpectedOneError
#define Shx_SetExpectedOneError Felis_SetExpectedOneError
#endif
#ifndef Shx_SetFuncExists
#define Shx_SetFuncExists Felis_SetFuncExists
#endif
#ifndef Shx_SetRegexLimits
#define Shx_SetRegexLimits Felis_SetRegexLimits
#endif
#ifndef Shx_SetSyntaxError
#define Shx_SetSyntaxError Felis_SetSyntaxError
#endif
#ifndef Shx_SetVarReader
#define Shx_SetVarReader Felis_SetVarReader
#endif
#ifndef Shx_ToFloat
#define Shx_ToFloat Felis_ToFloat
#endif
#ifndef Shx_ToText
#define Shx_ToText Felis_ToText
#endif
#ifndef Shx_TokenKeyword
#define Shx_TokenKeyword Felis_TokenKeyword
#endif
#ifndef Shx_TokenName
#define Shx_TokenName Felis_TokenName
#endif
#ifndef Shx_TokenText
#define Shx_TokenText Felis_TokenText
#endif
#ifndef Shx_TokenValue
#define Shx_TokenValue Felis_TokenValue
#endif
#ifndef Shx_UserTokenValue
#define Shx_UserTokenValue Felis_UserTokenValue
#endif

#endif /* FELIS_COMPAT_H */
