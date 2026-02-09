#include <ctype.h>
#include <string.h>

#include <HTUtils.h>
#include <HTString.h>

#include "mujs/dom.h"

mj_node_t *dom_root = NULL;
mj_node_t *dom_current = NULL;
static int dom_dirty = 0;

static void mj_dom_free_node(mj_node_t *node)
{
    if (!node) {
	return;
    }
    FREE(node->tag);
    FREE(node->id);
    FREE(node->class);
    FREE(node->text_content);
    FREE(node->on_click);
    FREE(node->on_load);
    FREE(node);
}

void mj_dom_free_tree(mj_node_t *node)
{
    mj_node_t *child;
    mj_node_t *next;

    if (!node) {
	return;
    }
    child = node->first_child;
    while (child) {
	next = child->next_sibling;
	mj_dom_free_tree(child);
	child = next;
    }
    mj_dom_free_node(node);
}

void mj_dom_reset(void)
{
    if (dom_root) {
	mj_dom_free_tree(dom_root);
    }
    dom_root = mj_dom_create_node(1, "document");
    dom_current = dom_root;
    dom_dirty = 0;
}

void mj_dom_set_current(mj_node_t *node)
{
    dom_current = node;
}

mj_node_t *mj_dom_create_node(int type, const char *tag)
{
    mj_node_t *node = typecalloc(mj_node_t);

    if (!node) {
	return NULL;
    }
    node->type = type;
    if (tag) {
	StrAllocCopy(node->tag, tag);
    }
    node->visible = 1;
    return node;
}

void mj_dom_append_child(mj_node_t *parent, mj_node_t *child)
{
    mj_node_t *cur;

    if (!child) {
	return;
    }
    if (!parent) {
	parent = dom_root;
    }
    child->parent = parent;
    if (!parent->first_child) {
	parent->first_child = child;
	return;
    }
    cur = parent->first_child;
    while (cur->next_sibling) {
	cur = cur->next_sibling;
    }
    cur->next_sibling = child;
}

void mj_dom_remove(mj_node_t *node)
{
    mj_node_t *cur;

    if (!node || !node->parent) {
	return;
    }
    if (node->parent->first_child == node) {
	node->parent->first_child = node->next_sibling;
    } else {
	cur = node->parent->first_child;
	while (cur && cur->next_sibling != node) {
	    cur = cur->next_sibling;
	}
	if (cur) {
	    cur->next_sibling = node->next_sibling;
	}
    }
    node->parent = NULL;
    node->next_sibling = NULL;
    mj_dom_free_tree(node);
    mj_dom_mark_dirty();
}

void mj_dom_clear_children(mj_node_t *node)
{
    mj_node_t *child;
    mj_node_t *next;

    if (!node) {
	return;
    }
    child = node->first_child;
    while (child) {
	next = child->next_sibling;
	mj_dom_free_tree(child);
	child = next;
    }
    node->first_child = NULL;
    mj_dom_mark_dirty();
}

void mj_dom_set_link_anchor(mj_node_t *node, void *anchor)
{
    if (node) {
	node->link_anchor = anchor;
    }
}

void mj_dom_set_text(mj_node_t *node, const char *text, int append)
{
    if (!node || !text) {
	return;
    }
    if (!append || node->text_content == NULL) {
	StrAllocCopy(node->text_content, text);
    } else {
	StrAllocCat(node->text_content, text);
    }
}

void mj_dom_set_inner_html(mj_node_t *node, const char *html)
{
    const char *lt;
    const char *gt;
    const char *end_tag;
    mj_node_t *child;
    mj_node_t *text_node;
    char tagbuf[64];
    char textbuf[256];
    size_t taglen;
    size_t textlen;

    if (!node || !html) {
    return;
    }
    mj_dom_clear_children(node);
    FREE(node->text_content);

    lt = strchr(html, '<');
    gt = lt ? strchr(lt, '>') : NULL;
    end_tag = gt ? strstr(gt, "</") : NULL;

    if (lt && gt && end_tag && end_tag > gt) {
    taglen = (size_t) (gt - lt - 1);
    if (taglen >= sizeof(tagbuf)) {
        taglen = sizeof(tagbuf) - 1;
    }
    memcpy(tagbuf, lt + 1, taglen);
    tagbuf[taglen] = '\0';
    child = mj_dom_create_node(1, tagbuf);
    if (child) {
        mj_dom_append_child(node, child);
        textlen = (size_t) (end_tag - gt - 1);
        if (textlen > 0) {
        if (textlen >= sizeof(textbuf)) {
            textlen = sizeof(textbuf) - 1;
        }
        memcpy(textbuf, gt + 1, textlen);
        textbuf[textlen] = '\0';
        text_node = mj_dom_create_node(3, "text");
        if (text_node) {
            mj_dom_set_text(text_node, textbuf, 0);
            mj_dom_append_child(child, text_node);
        }
        }
    }
    } else {
    mj_dom_set_text(node, html, 0);
    }
    mj_dom_mark_dirty();
}

static const char *mj_dom_strcasestr(const char *haystack, const char *needle)
{
    size_t nlen;
    const char *p;

    if (!haystack || !needle) {
	return NULL;
    }
    nlen = strlen(needle);
    if (nlen == 0) {
	return haystack;
    }
    for (p = haystack; *p; ++p) {
	if (!strncasecomp(p, needle, (int) nlen)) {
	    return p;
	}
    }
    return NULL;
}

void mj_dom_set_display(mj_node_t *node, const char *display)
{
    if (!node || !display) {
	return;
    }
    if (!strcasecomp(display, "none")) {
	node->visible = 0;
    } else {
	node->visible = 1;
    }
    mj_dom_mark_dirty();
}

void mj_dom_set_style(mj_node_t *node, const char *style)
{
    const char *p;

    if (!node || !style) {
	return;
    }
    p = mj_dom_strcasestr(style, "display");
    if (p) {
	p = strchr(p, ':');
	if (p) {
	    p++;
	    while (*p && isspace(UCH(*p))) {
		p++;
	    }
	    if (!strncasecomp(p, "none", 4)) {
		node->visible = 0;
	    }
	}
    }
}

void mj_dom_set_onclick(mj_node_t *node, const char *handler)
{
    if (!node) {
	return;
    }
    FREE(node->on_click);
    if (handler) {
	StrAllocCopy(node->on_click, handler);
    }
}

void mj_dom_set_onload(mj_node_t *node, const char *handler)
{
    if (!node) {
	return;
    }
    FREE(node->on_load);
    if (handler) {
	StrAllocCopy(node->on_load, handler);
    }
}

int mj_dom_is_visible(mj_node_t *node)
{
    mj_node_t *cur = node;

    while (cur) {
	if (!cur->visible) {
	    return 0;
	}
	cur = cur->parent;
    }
    return 1;
}

int mj_dom_consume_dirty(void)
{
    int value = dom_dirty;

    dom_dirty = 0;
    return value;
}

void mj_dom_mark_dirty(void)
{
    dom_dirty = 1;
}

mj_node_t *mj_dom_find_by_id(mj_node_t *root, const char *id)
{
    mj_node_t *child;
    mj_node_t *match;

    if (!root || !id) {
	return NULL;
    }
    if (root->id && !strcmp(root->id, id)) {
	return root;
    }
    child = root->first_child;
    while (child) {
	match = mj_dom_find_by_id(child, id);
	if (match) {
	    return match;
	}
	child = child->next_sibling;
    }
    return NULL;
}

mj_node_t *mj_dom_find_by_anchor(mj_node_t *root, void *anchor)
{
    mj_node_t *child;
    mj_node_t *match;

    if (!root || !anchor) {
	return NULL;
    }
    if (root->link_anchor == anchor) {
	return root;
    }
    child = root->first_child;
    while (child) {
	match = mj_dom_find_by_anchor(child, anchor);
	if (match) {
	    return match;
	}
	child = child->next_sibling;
    }
    return NULL;
}

void mj_dom_pop_to_tag(const char *tag)
{
    mj_node_t *cur = dom_current;

    if (!tag) {
	return;
    }
    while (cur && cur->tag && strcasecomp(cur->tag, tag)) {
	cur = cur->parent;
    }
    if (cur && cur->parent) {
	dom_current = cur->parent;
    }
}

void mj_dom_dump_tree(FILE *fp, mj_node_t *node, int depth)
{
    int i;

    if (!fp || !node) {
	return;
    }
    for (i = 0; i < depth; i++) {
	fputs("  ", fp);
    }
    fprintf(fp, "<%s id=\"%s\" class=\"%s\" visible=%d>\n",
	    node->tag ? node->tag : "",
	    node->id ? node->id : "",
	    node->class ? node->class : "",
	    node->visible);
    node = node->first_child;
    while (node) {
	mj_dom_dump_tree(fp, node, depth + 1);
	node = node->next_sibling;
    }
}
