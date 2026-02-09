#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <HTUtils.h>
#include <HTString.h>
#include <HTAlert.h>
#include <LYGlobalDefs.h>

#include <mujs.h>

#include "mujs/bridge.h"
#include "mujs/dom.h"

#ifdef USE_LIBCURL
#include <curl/curl.h>
#endif

#define MJ_NODE_TAG "mj_node"
#define MJ_STYLE_TAG "mj_style"
#define MJ_JS_LOG_PATH "/tmp/mynx-js.log"

typedef struct mj_script_item {
    char *code;
    struct mj_script_item *next;
} mj_script_item_t;

typedef struct mj_timer {
    time_t when;
    char *code;
    struct mj_timer *next;
} mj_timer_t;

typedef struct mj_kv {
    char *key;
    char *value;
    struct mj_kv *next;
} mj_kv_t;

static js_State *mj_js_state = NULL;
static int mj_js_disabled = 0;
static int mj_js_panic_active = 0;
static jmp_buf mj_js_panic_env;
static mj_script_item_t *script_head = NULL;
static mj_script_item_t *script_tail = NULL;
static mj_timer_t *timer_head = NULL;
static mj_kv_t *storage_head = NULL;
static int storage_count = 0;

static void mj_js_log(const char *fmt, ...);
static void mj_js_report(js_State *J, const char *message);
static void mj_js_panic(js_State *J);
static mj_kv_t *storage_find(const char *key, mj_kv_t **prev_out);
static void storage_set_item(const char *key, const char *value);
static void storage_remove_item(const char *key);
static void storage_clear_all(void);
static int style_hasproperty(js_State *J, void *data, const char *name);
static int style_putproperty(js_State *J, void *data, const char *name);
static void mj_js_appendChild(js_State *J);
static void mj_js_remove(js_State *J);

static void mj_js_log(const char *fmt, ...)
{
    FILE *fp;
    va_list ap;

    if (!debug_js) {
	return;
    }
    fp = fopen(MJ_JS_LOG_PATH, "a");
    if (!fp) {
	return;
    }
    va_start(ap, fmt);
    vfprintf(fp, fmt, ap);
    va_end(ap);
    fputc('\n', fp);
    fclose(fp);
}

static void mj_js_report(js_State *J GCC_UNUSED, const char *message)
{
    if (message && *message) {
	mj_js_log("JS report: %s", message);
    }
}

static void mj_js_panic(js_State *J GCC_UNUSED)
{
    mj_js_log("JS panic");
    if (mj_js_panic_active) {
	longjmp(mj_js_panic_env, 1);
    }
}

static void mj_js_setTimeout(js_State *J)
{
    const char *code = js_tostring(J, 1);
    int delay_ms = js_toint32(J, 2);
    mj_timer_t *timer;

    if (timer_head) {
	FREE(timer_head->code);
	FREE(timer_head);
	timer_head = NULL;
    }
    timer = typecalloc(mj_timer_t);
    if (!timer) {
	js_pushnumber(J, 0);
	return;
    }
    StrAllocCopy(timer->code, code);
    timer->when = time(NULL) + (delay_ms / 1000);
    timer_head = timer;
    js_pushnumber(J, 1);
}

static void mj_js_storage_getItem(js_State *J)
{
    const char *key = js_tostring(J, 1);
    mj_kv_t *item = key ? storage_find(key, NULL) : NULL;

    if (item && item->value) {
	js_pushstring(J, item->value);
    } else {
	js_pushnull(J);
    }
}

static void mj_js_storage_setItem(js_State *J)
{
    const char *key = js_tostring(J, 1);
    const char *value = js_tostring(J, 2);

    if (key) {
	storage_set_item(key, value ? value : "");
    }
    js_pushundefined(J);
}

static void mj_js_storage_removeItem(js_State *J)
{
    const char *key = js_tostring(J, 1);

    if (key) {
	storage_remove_item(key);
    }
    js_pushundefined(J);
}

static void mj_js_storage_clear(js_State *J)
{
    storage_clear_all();
    js_pushundefined(J);
}

static int storage_hasproperty(js_State *J, void *data GCC_UNUSED, const char *name)
{
    if (!strcmp(name, "length")) {
	js_pushnumber(J, storage_count);
	return 1;
    }
    if (!strcmp(name, "getItem")) {
	js_newcfunction(J, mj_js_storage_getItem, "getItem", 1);
	return 1;
    }
    if (!strcmp(name, "setItem")) {
	js_newcfunction(J, mj_js_storage_setItem, "setItem", 2);
	return 1;
    }
    if (!strcmp(name, "removeItem")) {
	js_newcfunction(J, mj_js_storage_removeItem, "removeItem", 1);
	return 1;
    }
    if (!strcmp(name, "clear")) {
	js_newcfunction(J, mj_js_storage_clear, "clear", 0);
	return 1;
    }
    return 0;
}

static mj_kv_t *storage_find(const char *key, mj_kv_t **prev_out)
{
    mj_kv_t *prev = NULL;
    mj_kv_t *cur = storage_head;

    if (!key) {
    if (prev_out) {
        *prev_out = NULL;
    }
    return NULL;
    }
    while (cur) {
    if (cur->key && !strcmp(cur->key, key)) {
        break;
    }
    prev = cur;
    cur = cur->next;
    }
    if (prev_out) {
    *prev_out = prev;
    }
    return cur;
}

static void storage_set_item(const char *key, const char *value)
{
    mj_kv_t *item = storage_find(key, NULL);

    if (item) {
	StrAllocCopy(item->value, value);
	return;
    }
    item = typecalloc(mj_kv_t);
    if (!item) {
	return;
    }
    StrAllocCopy(item->key, key);
    StrAllocCopy(item->value, value);
    item->next = storage_head;
    storage_head = item;
    storage_count++;
}

static void storage_remove_item(const char *key)
{
    mj_kv_t *prev = NULL;
    mj_kv_t *item = storage_find(key, &prev);

    if (!item) {
	return;
    }
    if (prev) {
	prev->next = item->next;
    } else {
	storage_head = item->next;
    }
    FREE(item->key);
    FREE(item->value);
    FREE(item);
    storage_count--;
}

static void storage_clear_all(void)
{
    mj_kv_t *cur = storage_head;
    mj_kv_t *next;

    while (cur) {
	next = cur->next;
	FREE(cur->key);
	FREE(cur->value);
	FREE(cur);
	cur = next;
    }
    storage_head = NULL;
    storage_count = 0;
}

static void push_node_object(js_State *J, mj_node_t *node);

static int node_hasproperty(js_State *J, void *data, const char *name)
{
    mj_node_t *node = (mj_node_t *) data;

    if (!strcmp(name, "id")) {
	js_pushstring(J, node && node->id ? node->id : "");
	return 1;
    }
    if (!strcmp(name, "className")) {
	js_pushstring(J, node && node->class ? node->class : "");
	return 1;
    }
    if (!strcmp(name, "tagName")) {
	js_pushstring(J, node && node->tag ? node->tag : "");
	return 1;
    }
    if (!strcmp(name, "textContent")) {
	js_pushstring(J, node && node->text_content ? node->text_content : "");
	return 1;
    }
    if (!strcmp(name, "innerHTML")) {
	js_pushstring(J, node && node->text_content ? node->text_content : "");
	return 1;
    }
    if (!strcmp(name, "style")) {
	js_newuserdatax(J, MJ_STYLE_TAG, node, style_hasproperty, style_putproperty, NULL, NULL);
	return 1;
    }
    if (!strcmp(name, "appendChild")) {
	js_newcfunction(J, mj_js_appendChild, "appendChild", 1);
	return 1;
    }
    if (!strcmp(name, "remove")) {
	js_newcfunction(J, mj_js_remove, "remove", 0);
	return 1;
    }
    if (!strcmp(name, "onclick")) {
	js_pushstring(J, node && node->on_click ? node->on_click : "");
	return 1;
    }
    if (!strcmp(name, "onload")) {
	js_pushstring(J, node && node->on_load ? node->on_load : "");
	return 1;
    }
    return 0;
}

static int node_putproperty(js_State *J, void *data, const char *name)
{
    mj_node_t *node = (mj_node_t *) data;
    const char *value = js_tostring(J, -1);

    if (!node || !name) {
	return 0;
    }
    if (!strcmp(name, "id")) {
	StrAllocCopy(node->id, value);
	return 1;
    }
    if (!strcmp(name, "className") || !strcmp(name, "class")) {
	StrAllocCopy(node->class, value);
	return 1;
    }
    if (!strcmp(name, "textContent")) {
	mj_dom_set_text(node, value, 0);
	mj_dom_mark_dirty();
	return 1;
    }
    if (!strcmp(name, "innerHTML")) {
	mj_dom_set_inner_html(node, value);
	return 1;
    }
    if (!strcmp(name, "onclick")) {
	mj_dom_set_onclick(node, value);
	return 1;
    }
    if (!strcmp(name, "onload")) {
	mj_dom_set_onload(node, value);
	return 1;
    }
    return 0;
}

static int style_hasproperty(js_State *J, void *data, const char *name)
{
    mj_node_t *node = (mj_node_t *) data;

    if (!strcmp(name, "display")) {
	if (node && node->visible == 0) {
	    js_pushstring(J, "none");
	} else {
	    js_pushstring(J, "block");
	}
	return 1;
    }
    return 0;
}

static int style_putproperty(js_State *J, void *data, const char *name)
{
    mj_node_t *node = (mj_node_t *) data;
    const char *value = js_tostring(J, -1);

    if (!node) {
	return 0;
    }
    if (!strcmp(name, "display")) {
	mj_dom_set_display(node, value);
	return 1;
    }
    return 0;
}

static void push_node_object(js_State *J, mj_node_t *node)
{
    if (!node) {
	js_pushnull(J);
	return;
    }
    js_newuserdatax(J, MJ_NODE_TAG, node, node_hasproperty, node_putproperty, NULL, NULL);
}

static void mj_js_getElementById(js_State *J)
{
    const char *id = js_tostring(J, 1);
    mj_node_t *node = mj_dom_find_by_id(dom_root, id);

    push_node_object(J, node);
}

static void mj_js_createElement(js_State *J)
{
    const char *tag = js_tostring(J, 1);
    mj_node_t *node = mj_dom_create_node(1, tag);

    push_node_object(J, node);
}

static void mj_js_appendChild(js_State *J)
{
    mj_node_t *parent = (mj_node_t *) js_touserdata(J, 0, MJ_NODE_TAG);
    mj_node_t *child = (mj_node_t *) js_touserdata(J, 1, MJ_NODE_TAG);

    if (parent && child) {
	mj_dom_append_child(parent, child);
	mj_dom_mark_dirty();
    }
    js_pushundefined(J);
}

static void mj_js_remove(js_State *J)
{
    mj_node_t *node = (mj_node_t *) js_touserdata(J, 0, MJ_NODE_TAG);

    if (node) {
	mj_dom_remove(node);
    }
    js_pushundefined(J);
}
#ifdef USE_LIBCURL
typedef struct {
    char *data;
    size_t size;
} mj_fetch_buf_t;

static size_t mj_fetch_write(void *contents, size_t size, size_t nmemb, void *userp)
{
    size_t total = size * nmemb;
    mj_fetch_buf_t *buf = (mj_fetch_buf_t *) userp;
    char *next = realloc(buf->data, buf->size + total + 1);

    if (!next) {
	return 0;
    }
    buf->data = next;
    memcpy(buf->data + buf->size, contents, total);
    buf->size += total;
    buf->data[buf->size] = '\0';
    return total;
}

static void mj_js_fetch(js_State *J)
{
    const char *url = js_tostring(J, 1);
    CURL *curl;
    mj_fetch_buf_t buf;

    buf.data = NULL;
    buf.size = 0;
    curl = curl_easy_init();
    if (!curl) {
	js_pushnull(J);
	return;
    }
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mj_fetch_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &buf);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    if (curl_easy_perform(curl) != CURLE_OK) {
	curl_easy_cleanup(curl);
	FREE(buf.data);
	js_pushnull(J);
	return;
    }
    curl_easy_cleanup(curl);
    js_pushstring(J, buf.data ? buf.data : "");
    FREE(buf.data);
}
#endif

static void init_dom_bindings(js_State *J)
{
    js_newobject(J);
    js_newcfunction(J, mj_js_getElementById, "getElementById", 1);
    js_setproperty(J, -2, "getElementById");
    js_newcfunction(J, mj_js_createElement, "createElement", 1);
    js_setproperty(J, -2, "createElement");
    js_setglobal(J, "document");

    js_newobject(J);
    js_newcfunction(J, mj_js_setTimeout, "setTimeout", 2);
    js_setproperty(J, -2, "setTimeout");
#ifdef USE_LIBCURL
    js_newcfunction(J, mj_js_fetch, "fetch", 1);
    js_setproperty(J, -2, "fetch");
    js_newcfunction(J, mj_js_fetch, "fetch", 1);
    js_setglobal(J, "fetch");
#endif
    js_setglobal(J, "window");

    js_newuserdatax(J, "mj_storage", NULL, storage_hasproperty, NULL, NULL, NULL);
    js_setglobal(J, "localStorage");
}

void mj_js_init(void)
{
    if (mj_js_state) {
	js_freestate(mj_js_state);
    }
    mj_js_disabled = 0;
    mj_js_panic_active = 1;
    if (setjmp(mj_js_panic_env)) {
	mj_js_panic_active = 0;
	mj_js_disabled = 1;
	return;
    }
    mj_js_state = js_newstate(NULL, NULL, 0);
    if (!mj_js_state) {
	mj_js_panic_active = 0;
	return;
    }
    js_atpanic(mj_js_state, mj_js_panic);
    js_setreport(mj_js_state, mj_js_report);
    init_dom_bindings(mj_js_state);
    mj_js_panic_active = 0;
    mj_js_log("MuJS initialized");
}

void mj_js_shutdown(void)
{
    mj_script_item_t *item = script_head;
    mj_script_item_t *next;

    while (item) {
	next = item->next;
	FREE(item->code);
	FREE(item);
	item = next;
    }
    script_head = NULL;
    script_tail = NULL;
    if (timer_head) {
	FREE(timer_head->code);
	FREE(timer_head);
	timer_head = NULL;
    }
    storage_clear_all();
    if (mj_js_state) {
	js_freestate(mj_js_state);
	mj_js_state = NULL;
    }
}

void mj_js_queue_script(const char *code)
{
    mj_script_item_t *item;

    if (!code || !*code || mj_js_disabled) {
	return;
    }
    item = typecalloc(mj_script_item_t);
    if (!item) {
	return;
    }
    StrAllocCopy(item->code, code);
    if (script_tail) {
	script_tail->next = item;
    } else {
	script_head = item;
    }
    script_tail = item;
}

static void mj_js_run_script(const char *code, const char *label)
{
    int rc;

    if (!mj_js_state || !code || mj_js_disabled) {
	return;
    }
    mj_js_panic_active = 1;
    if (setjmp(mj_js_panic_env)) {
	mj_js_panic_active = 0;
	mj_js_disabled = 1;
	HTUserMsg("JS panic: disabled");
	return;
    }
    mj_js_log("JS exec (%s): %s", label ? label : "inline", code);
    rc = js_dostring(mj_js_state, code);
    mj_js_panic_active = 0;
    if (rc) {
	const char *msg = js_trystring(mj_js_state, -1, "JS error");
	HTUserMsg(msg);
	mj_js_log("JS error: %s", msg);
	js_pop(mj_js_state, 1);
    }
}

void mj_js_run_queued_scripts(void)
{
    mj_script_item_t *item = script_head;
    mj_script_item_t *next;

    if (mj_js_disabled) {
	return;
    }
    while (item) {
	next = item->next;
	mj_js_run_script(item->code, "script");
	FREE(item->code);
	FREE(item);
	item = next;
    }
    script_head = NULL;
    script_tail = NULL;

    if (debug_js && dom_root) {
	FILE *fp = fopen(MJ_JS_LOG_PATH, "a");
	if (fp) {
	    fputs("DOM tree:\n", fp);
	    mj_dom_dump_tree(fp, dom_root, 0);
	    fclose(fp);
	}
    }
}

void mj_js_trigger_event(mj_node_t *node, const char *event_type)
{
    const char *handler = NULL;

    if (!node || !event_type || mj_js_disabled) {
	return;
    }
    if (!strcmp(event_type, "click")) {
	handler = node->on_click;
    } else if (!strcmp(event_type, "load")) {
	handler = node->on_load;
    }
    if (handler && *handler) {
	mj_js_run_script(handler, event_type);
    }
}

int mj_js_poll_timers(void)
{
    time_t now;

    if (!timer_head || !mj_js_state || mj_js_disabled) {
	return 0;
    }
    now = time(NULL);
    if (now >= timer_head->when) {
	mj_js_run_script(timer_head->code, "setTimeout");
	FREE(timer_head->code);
	FREE(timer_head);
	timer_head = NULL;
	return 1;
    }
    return 0;
}
