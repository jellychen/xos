/**
 * @file debugger.inc
 * @brief QuickJS frame access compiled inside quickjs.c only for Inspector builds.
 */

/**
 * @brief Attach to one context per heap. Passing NULL detaches it.
 * @param ctx Target context.
 * @param hooks Callback table borrowed until detach, or null to detach.
 * @return False if the heap is busy or already has an inspector.
 */
bool PetSetDebugger(JSContext* ctx, PetDebugHooks* hooks) {
    if (hooks && (ctx->rt->debug_context || ctx->rt->current_stack_frame)) {
        return false;
    }
    ctx->rt->debug_context = hooks ? ctx : NULL;
    ctx->debug_hooks       = hooks;
    return true;
}

/**
 * @brief Service startup and queued commands on entry from the host.
 * @param ctx Context about to run code.
 * @return True if the debugger is attached and script caching should be skipped.
 */
bool PetBeforeExecution(JSContext* ctx) {
    PetDebugHooks* hooks = ctx->debug_hooks;
    if (hooks && !hooks->busy_) {
        hooks->before_execution_(hooks->owner_);
    }
    return hooks != NULL;
}

/**
 * @brief Enumerate executable locations in the compiled script and its nested functions.
 * @param function Borrowed compiled function.
 * @param visit Visitor called once per trace location.
 * @param owner Payload passed through to the visitor.
 */
void PetVisitLocations(JSValueConst function, PetDebugLocation* visit, void* owner) {
    if (JS_VALUE_GET_TAG(function) != JS_TAG_FUNCTION_BYTECODE) {
        return;
    }
    JSFunctionBytecode* b = JS_VALUE_GET_PTR(function);
    for (int i = 0; i < b->byte_code_len;) {
        const uint8_t* pc = b->byte_code_buf + i;
        if (*pc == OP_pet_trace) {
            visit(owner, get_u32(pc + 5), get_u32(pc + 9));
        }
        i += short_opcode_info(*pc).size;
    }
    for (int i = 0; i < b->cpool_count; ++i) {
        PetVisitLocations(b->cpool[i], visit, owner);
    }
}

/**
 * @brief Match an instrumented JavaScript frame owned by the debuggee.
 * @param ctx Paused debuggee.
 * @param sf Non-null stack frame borrowed for inspection.
 * @return True for a visible frame in this context.
 */
static bool PetIsFrame(JSContext* ctx, JSStackFrame* sf) {
    if (!JS_IsObject(sf->cur_func)) {
        return false;
    }
    JSObject* object = JS_VALUE_GET_OBJ(sf->cur_func);
    return js_class_has_bytecode(object->class_id) &&
           object->u.func.function_bytecode->realm == ctx && sf->debug_pc;
}

/**
 * @brief Count instrumented stack frames in the debuggee.
 * @param ctx Paused debuggee.
 * @return Number of visible JavaScript frames.
 */
int PetFrameCount(JSContext* ctx) {
    int count = 0;
    for (JSStackFrame* sf = ctx->rt->current_stack_frame; sf; sf = sf->prev_frame) {
        count += PetIsFrame(ctx, sf);
    }
    return count;
}

/**
 * @brief Resolve one visible stack frame by depth.
 * @param ctx Paused debuggee.
 * @param index Zero-based frame depth.
 * @return Frame borrowed until resume, or null if absent.
 */
static JSStackFrame* PetFindFrame(JSContext* ctx, int index) {
    for (JSStackFrame* sf = ctx->rt->current_stack_frame; sf; sf = sf->prev_frame) {
        if (PetIsFrame(ctx, sf) && index-- == 0) {
            return sf;
        }
    }
    return NULL;
}

/**
 * @brief Read frame metadata by depth, starting at zero for the most recent frame.
 * @param ctx Paused debuggee.
 * @param index Zero-based frame depth.
 * @param result Receives borrowed frame metadata on success.
 * @return False for a missing frame.
 */
bool PetGetFrame(JSContext* ctx, int index, PetDebugFrame* result) {
    JSStackFrame* sf = PetFindFrame(ctx, index);
    if (!sf) {
        return false;
    }
    result->script_   = get_u32(sf->debug_pc);
    result->line_     = get_u32(sf->debug_pc + 4);
    result->column_   = get_u32(sf->debug_pc + 8);
    result->name_     = JS_VALUE_GET_OBJ(sf->cur_func)->u.func.function_bytecode->func_name;
    result->receiver_ = sf->debug_this;
    return true;
}

/**
 * @brief Preserve the first visible binding when a lexical name shadows an outer one.
 * @param ctx Paused debuggee.
 * @param obj Scope snapshot being populated.
 * @param name Borrowed property atom.
 * @param value Borrowed local or captured value.
 * @return Negative on a property definition failure.
 */
static int PetAddLocal(JSContext* ctx, JSValue obj, JSAtom name, JSValue value) {
    if (!name || name == JS_ATOM__ret_ || name == JS_ATOM__var_ || name == JS_ATOM__arg_var_ ||
        name == JS_ATOM_home_object || name == JS_ATOM_new_target ||
        name == JS_ATOM_this_active_func || name == JS_ATOM_this ||
        JS_GetOwnProperty(ctx, NULL, obj, name) > 0) {
        return 0;
    }
    if (JS_IsUninitialized(value)) {
        value = JS_UNDEFINED;
    }
    return JS_DefinePropertyValue(ctx, obj, name, js_dup(value), JS_PROP_ENUMERABLE);
}

/**
 * @brief Copy visible variables into a new prototype-less scope object.
 * @param ctx Paused debuggee.
 * @param index Zero-based frame depth.
 * @return Owned scope snapshot or exception sentinel.
 */
JSValue PetFrameLocals(JSContext* ctx, int index) {
    JSStackFrame* sf = PetFindFrame(ctx, index);
    if (!sf) {
        return JS_ThrowTypeError(ctx, "expired call frame");
    }
    JSObject*           function = JS_VALUE_GET_OBJ(sf->cur_func);
    JSFunctionBytecode* b        = function->u.func.function_bytecode;
    JSValue             locals   = JS_NewObjectProto(ctx, JS_NULL);
    if (JS_IsException(locals)) {
        return locals;
    }
    int i = get_u16(sf->debug_pc + 12) - 1;
    while (i >= 0) {
        JSVarDef* vd = &b->vardefs[b->arg_count + i];
        if (PetAddLocal(ctx, locals, vd->var_name, sf->var_buf[i]) < 0) {
            goto fail;
        }
        i = vd->scope_next;
    }
    for (i = 0; i < b->arg_count; ++i) {
        if (PetAddLocal(ctx, locals, b->vardefs[i].var_name, sf->arg_buf[i]) < 0) {
            goto fail;
        }
    }
    for (i = 0; i < b->var_count; ++i) {
        JSVarDef* vd = &b->vardefs[b->arg_count + i];
        if (!vd->scope_level && PetAddLocal(ctx, locals, vd->var_name, sf->var_buf[i]) < 0) {
            goto fail;
        }
    }
    for (i = 0; i < b->closure_var_count; ++i) {
        JSVarRef* ref = function->u.func.var_refs[i];
        if (ref && PetAddLocal(ctx, locals, b->closure_var[i].var_name, *ref->pvalue) < 0) {
            goto fail;
        }
    }
    return locals;
fail:
    JS_FreeValue(ctx, locals);
    return JS_EXCEPTION;
}

/**
 * @brief Evaluate an expression in a suspended lexical scope, returning an owned result.
 * @param ctx Paused debuggee.
 * @param index Zero-based frame depth.
 * @param input Terminated expression borrowed during evaluation.
 * @param length Source length in bytes excluding the terminator.
 * @return Owned evaluation result or exception sentinel.
 */
JSValue PetFrameEval(JSContext* ctx, int index, const char* input, size_t length) {
    JSStackFrame* sf = PetFindFrame(ctx, index);
    if (!sf) {
        return JS_ThrowTypeError(ctx, "expired call frame");
    }
    JSStackFrame* saved          = ctx->rt->current_stack_frame;
    ctx->rt->current_stack_frame = sf;
    JSValue result               = JS_EvalInternal(
        ctx,
        JS_UNDEFINED,
        input,
        length,
        "<inspector>",
        1,
        JS_EVAL_TYPE_DIRECT,
        get_u16(sf->debug_pc + 12) - 1);
    ctx->rt->current_stack_frame = saved;
    return result;
}
